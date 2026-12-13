#!/usr/bin/env python3
"""Extract MvM schedules from saved Team Fortress Wiki HTML, without network access."""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
from html.parser import HTMLParser
import json
from pathlib import Path
import re
from urllib.parse import unquote


MAP_IDS = {
    "bigrock": "mvm_bigrock",
    "coal town": "mvm_coaltown",
    "decoy": "mvm_decoy",
    "ghost town": "mvm_coaltown_event",
    "mannhattan": "mvm_mannhattan",
    "mannworks": "mvm_mannworks",
    "rottenburg": "mvm_rottenburg",
}
VOID_TAGS = {
    "area", "base", "br", "col", "embed", "hr", "img", "input", "link",
    "meta", "param", "source", "track", "wbr",
}
IGNORED_TAGS = {"script", "style", "noscript"}
HEADING_TAGS = {"h2", "h3", "h4", "h5", "h6"}
PACK_FIELDS = ("batch", "max_active", "total", "start_delay", "interval", "credits")
LEADERBOARD_ICON = re.compile(r"Leaderboard[_ ]class[_ ]([^/]+?)\.png", re.IGNORECASE)
SAVED_SOURCE = re.compile(r"^\s*saved from url=\(\d+\)(https?://\S+)\s*$")


@dataclass(eq=False)
class Element:
    tag: str
    attributes: dict[str, str] = field(default_factory=dict)
    children: list[str | Element] = field(default_factory=list)

    def elements(self, tags=None):
        for child in self.children:
            if isinstance(child, Element) and (tags is None or child.tag in tags):
                yield child

    def select(self, tag=None):
        for child in self.elements():
            if tag is None or child.tag == tag:
                yield child
            yield from child.select(tag)


class Document(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.root = Element("")
        self.stack = [self.root]
        self.source = ""

    def handle_starttag(self, tag, attrs):
        element = Element(tag, {key: value or "" for key, value in attrs})
        self.stack[-1].children.append(element)
        if tag not in VOID_TAGS:
            self.stack.append(element)

    def handle_startendtag(self, tag, attrs):
        self.handle_starttag(tag, attrs)
        if tag not in VOID_TAGS:
            self.stack.pop()

    def handle_endtag(self, tag):
        for index in range(len(self.stack) - 1, 0, -1):
            if self.stack[index].tag == tag:
                del self.stack[index:]
                return

    def handle_data(self, data):
        self.stack[-1].children.append(data)

    def handle_comment(self, data):
        if match := SAVED_SOURCE.fullmatch(data):
            self.source = match[1]


def inner_text(element, note_icons=False):
    if element.tag in IGNORED_TAGS:
        return ""
    if element.tag == "br":
        return "\n"
    if element.tag == "img":
        alt = element.attributes.get("alt", "")
        return f" {alt} " if note_icons and alt in {"+", "−", "-"} else ""

    content = "".join(
        inner_text(child, note_icons) if isinstance(child, Element)
        else re.sub(r"[\r\n\t]+", " ", child)
        for child in element.children
    )
    return f"\n{content}\n" if element.tag in {"p", "li", "ul", "ol"} else content


def text(element):
    return " ".join(inner_text(element).split()) if element is not None else ""


def notes(element):
    if element is None:
        return []
    return [
        item for line in inner_text(element, note_icons=True).splitlines()
        if (item := " ".join(line.split())) and item not in {"—", "–", "-"}
    ]


def tooltips(element):
    if element is None:
        return []

    return [
        " ".join(value.split())
        for child in [element, *element.select()]
        if (value := child.attributes.get("title")) and
        (child.attributes.get("id") == "tooltip" or child.tag == "abbr")
    ]


def table_rows(table):
    yield from table.elements({"tr"})
    for section in table.elements({"thead", "tbody", "tfoot"}):
        yield from section.elements({"tr"})


def expand_table(rows):
    """Keep the original cell objects to detect vertical spans shared by squad members."""
    carried = {}
    for row_index, row in enumerate(rows):
        current = {
            column: cell for column, (end, cell) in carried.items() if row_index < end
        }
        column = 0
        cells = list(row.elements({"th", "td"}))
        for cell in cells:
            while column in current:
                column += 1
            width = int(cell.attributes.get("colspan", 1))
            height = int(cell.attributes.get("rowspan", 1))
            if width <= 0 or height < 0:
                raise ValueError(f"invalid table spans {(width, height)}")
            end = row_index + height if height else len(rows)
            for position in range(column, column + width):
                if position in current:
                    raise ValueError(f"overlapping table spans on row {row_index + 1}")
                current[position] = cell
                carried[position] = (end, cell)
            column += width
        yield cells, current


def unit_icons(cell):
    def visit(element, within_red=False, within_blue=False):
        style = element.attributes.get("style", "").casefold()
        within_red = within_red or "#bf1603" in style
        within_blue = within_blue or any(
            "#1e87b9" in child.attributes.get("style", "").casefold()
            for child in element.elements()
        )
        if element.tag == "img":
            source = unquote(element.attributes.get("src", ""))
            if match := LEADERBOARD_ICON.search(source):
                key = re.sub(r"\s+", "_", match[1]).casefold()
                label = element.attributes.get("alt", "").strip()
                yield {
                    "key": key,
                    "label": label or key.replace("_", " "),
                    "giant": within_red and key != "tank",
                    "crit": within_blue,
                }
        for child in element.elements():
            yield from visit(child, within_red, within_blue)

    return list(visit(cell)) if cell is not None else []


def card_name(title):
    return re.sub(r"\s*\(mission\)\s*$", "", title, flags=re.IGNORECASE)


def mission_details(article):
    try:
        infobox = next(
            table for table in article.select("table")
            if "infobox" in table.attributes.get("class", "").split()
        )
    except StopIteration:
        raise ValueError("mission infobox missing") from None

    details = []
    map_id = ""
    for row in table_rows(infobox):
        cells = list(row.elements({"td"}))
        if len(cells) != 2:
            continue
        key = text(cells[0]).rstrip(":")
        value = text(cells[1])
        if key and value:
            details.append([key, value])
        if key.casefold() == "map":
            link = next(cells[1].select("a"), None)
            map_id = MAP_IDS.get(text(link).casefold(), "")

    fields = {name.casefold(): value for name, value in details}
    key = fields.get("file name", "").casefold().removesuffix(".pop")
    if not map_id or not re.fullmatch(r"mvm_[a-z0-9_]+", key):
        raise ValueError(f"invalid mission identity {key!r} on map {map_id!r}")
    fields["file name"] = key
    return details, fields, map_id


def find_wave_table(article):
    for table in article.select("table"):
        first_row = next(table_rows(table), None)
        if first_row is not None:
            headers = list(first_row.elements({"th", "td"}))
            if headers and text(headers[0]).casefold() == "sub-wave":
                return table
    raise ValueError("wave table missing")


def wave_table_layout(headers):
    columns = {}
    offset = 0
    for header in headers:
        width = int(header.attributes.get("colspan", 1))
        label = text(header).casefold()
        columns[label] = tuple(range(offset, offset + width))
        offset += width

    try:
        groups, units, counts, delays, credits = (
            columns["sub-wave"], columns["class"], columns["count"],
            columns["delay(s)"], columns["credits"],
        )
    except KeyError as error:
        raise ValueError(f"missing table column {error.args[0]}") from None

    if tuple(map(len, (groups, units, counts, delays, credits))) != (1, 3, 3, 2, 1):
        raise ValueError("unexpected wave header widths")
    return groups[0], units, (*counts, *delays, *credits)


def parse_waves(table):
    expanded = expand_table(list(table_rows(table)))
    header, _ = next(expanded)
    group_column, unit_columns, pack_columns = wave_table_layout(header)
    waves = []
    wave = None
    group = None
    group_cell = None
    pack_cells = None
    pack = None
    for cells, columns in expanded:
        row_text = text(cells[0]) if cells else ""
        if len(cells) == 1 and re.match(r"^Wave\s+\d+\b", row_text, re.IGNORECASE):
            wave = {"label": row_text, "groups": []}
            waves.append(wave)
            group = group_cell = pack_cells = pack = None
            continue

        if not cells or wave is None:
            continue

        current_group = columns.get(group_column)
        if current_group is None:
            raise ValueError(f"{wave['label']}: row has no group cell")
        if current_group is not group_cell:
            identifier = text(current_group)
            if not identifier:
                raise ValueError(f"{wave['label']}: group has no label")
            group = {
                "id": identifier,
                "support": identifier.casefold().startswith("support"),
                "notes": tooltips(current_group),
                "packs": [],
            }
            wave["groups"].append(group)
            group_cell = current_group
            pack_cells = pack = None

        class_cell, skill_cell, note_cell = (columns.get(index) for index in unit_columns)
        if class_cell is None:
            if len(cells) == 1 and cells[0] is group_cell:
                continue  # Some squad groups have a header-only row of their own.
            raise ValueError(f"{wave['label']} {group['id']}: missing class cell")

        current_pack = tuple(columns.get(index) for index in pack_columns)
        if current_pack != pack_cells:
            pack = {
                field_name: text(cell)
                for field_name, cell in zip(PACK_FIELDS, current_pack)
            }
            column_notes = {
                field_name: hints
                for field_name, cell in zip(PACK_FIELDS, current_pack)
                if (hints := tooltips(cell))
            }
            if column_notes:
                pack["column_notes"] = column_notes
                pack["notes"] = list(dict.fromkeys(
                    hint for hints in column_notes.values() for hint in hints
                ))
            pack["units"] = []
            group["packs"].append(pack)
            pack_cells = current_pack

        icons = unit_icons(class_cell)
        explicit_name = text(class_cell)
        name = " / ".join(dict.fromkeys(icon["label"] for icon in icons))
        if explicit_name:
            if name and (re.fullmatch(r"Type\s+\d+", explicit_name, re.IGNORECASE) or
                         re.match(r"^\d+\s*/\s*\d+", explicit_name)):
                name = f"{name} ({explicit_name})"
            else:
                name = explicit_name
        if not name:
            raise ValueError(f"{wave['label']} {group['id']}: unit has neither icon nor name")
        pack["units"].append({
            "name": name,
            "skill": text(skill_cell),
            "notes": list(dict.fromkeys([
                *notes(note_cell), *tooltips(note_cell), *tooltips(class_cell), *tooltips(skill_cell),
            ])),
            "icons": icons,
        })

    if not waves or any(not wave["groups"] for wave in waves):
        raise ValueError("no complete wave in table")
    for wave in waves:
        for group in wave["groups"]:
            if not group["packs"]:
                raise ValueError(f"{wave['label']} {group['id']}: empty group")
    return waves


def mission_notes(article):
    sections = []
    section = "Description"
    for child in article.elements():
        if child.tag in HEADING_TAGS:
            heading = next(
                (node for node in child.select("span")
                 if "mw-headline" in node.attributes.get("class", "").split()),
                child,
            )
            section = text(heading)
        elif child.tag in {"p", "ul", "ol", "dl"}:
            if value := "\n".join(notes(child)):
                sections.append({"section": section, "text": value})
    return sections


def extract(path):
    document = Document()
    document.feed(path.read_text(encoding="utf-8-sig"))
    document.close()
    try:
        article = next(
            element for element in document.root.select("div")
            if "mw-parser-output" in element.attributes.get("class", "").split()
        )
    except StopIteration:
        raise ValueError("MediaWiki article missing") from None

    details, fields, map_id = mission_details(article)
    title = card_name(fields.get("name", ""))
    difficulty = fields.get("difficulty", "")
    if not title or not difficulty:
        raise ValueError("mission title or difficulty missing")

    waves = parse_waves(find_wave_table(article))
    expected_waves = re.match(r"^\d+", fields.get("waves", ""))
    if expected_waves and len(waves) != int(expected_waves[0]):
        raise ValueError(f"{title}: read {len(waves)} waves, expected {expected_waves[0]}")

    source = document.source
    if not source:
        source = next(
            (link.attributes.get("href", "") for link in document.root.select("link")
             if link.attributes.get("rel") == "canonical"),
            "",
        )

    return {
        "key": fields["file name"],
        "map_id": map_id,
        "title": title,
        "difficulty": difficulty,
        "source": source.split("#", 1)[0],
        "details": details,
        "notes": mission_notes(article),
        "waves": waves,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="directory with the saved .html files")
    parser.add_argument("output", type=Path, help="path for the generated JSON catalogue")
    args = parser.parse_args()

    paths = sorted(path for path in args.input.rglob("*.html")
                   if not any(part.endswith("_files") for part in path.relative_to(args.input).parts))
    if not paths:
        parser.exit(1, f"{args.input}: no HTML files found\n")

    missions = []
    keys = set()
    for path in paths:
        try:
            mission = extract(path)
            if mission["key"] in keys:
                raise ValueError(f"duplicate key {mission['key']!r}")
        except (OSError, ValueError) as error:
            parser.exit(1, f"{path}: {error}\n")
        missions.append(mission)
        keys.add(mission["key"])

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(missions, ensure_ascii=False, indent=2) + "\n",
                           encoding="utf-8")
    print(f"{len(missions)} missions, {sum(len(mission['waves']) for mission in missions)} waves")


if __name__ == "__main__":
    main()
