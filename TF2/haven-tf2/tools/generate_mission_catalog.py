#!/usr/bin/env python3
"""Compile extracted MvM mission JSON into a C++ mission catalogue."""

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
import unicodedata


DISPLAY_SYMBOLS = str.maketrans({
    "∞": "illimite",
    "—": "-",
    "–": "-",
    "−": "-",
    "’": "'",
    "‘": "'",
    "“": '"',
    "”": '"',
    "…": "...",
    "×": "x",
    "≥": ">=",
    "≤": "<=",
    "±": "+/-",
    "\u00a0": " ",
})

CPP_ESCAPES = {"\\": r"\\", '"': r'\"', "\n": r"\n", "\r": r"\r", "\t": r"\t"}
PACK_FIELDS = ("batch", "max_active", "total", "start_delay", "interval", "credits")
PACK_LABELS = {
    "batch": "Par lot",
    "max_active": "Actifs max",
    "total": "Total",
    "start_delay": "Delai initial",
    "interval": "Intervalle",
    "credits": "Credits",
}
IDENTIFIER = re.compile(r"mvm_[a-z0-9_]+\Z")


def cpp_string(value):
    normalized = unicodedata.normalize("NFKD", value.translate(DISPLAY_SYMBOLS))
    plain = "".join(char for char in normalized if not unicodedata.combining(char))
    # Keep an explicit escape for any symbol with no ASCII display equivalent.
    plain = plain.encode("ascii", "backslashreplace").decode("ascii")
    escaped = []
    for char in plain:
        if char in CPP_ESCAPES:
            escaped.append(CPP_ESCAPES[char])
        elif ord(char) < 32 or ord(char) == 127:
            escaped.append(f"\\{ord(char):03o}")
        else:
            escaped.append(char)
    return '"' + "".join(escaped) + '"'


def record(fields):
    return "{" + ", ".join(fields) + "}"


def strings(values):
    return record(cpp_string(value) for value in values)


def flag(value):
    return "true" if value else "false"


class BackingArray:
    def __init__(self, value_type, name):
        self.value_type = value_type
        self.name = name
        self.values = []
        self.offsets = {}

    def subspan(self, records):
        records = tuple(records)
        if not records:
            return "{}"
        if records not in self.offsets:
            self.offsets[records] = len(self.values)
            self.values.extend(records)
        return f"{self.name}.subspan({self.offsets[records]}, {len(records)})"

    def render(self):
        if not self.values:
            return
        storage_name = self.name + "_storage"
        yield f"constexpr {self.value_type} {storage_name}[] = {{"
        for value in self.values:
            yield f"    {value},"
        yield "};"
        yield f"constexpr std::span<const {self.value_type}> {self.name}{{{storage_name}}};"
        yield ""


def render_icon(icon):
    return record((
        cpp_string(icon["key"]),
        cpp_string(icon["label"]),
        flag(icon.get("giant", False)),
        flag(icon.get("crit", False)),
    ))


def pack_notes(pack):
    columns = pack.get("column_notes", {})
    cell_notes = {note for notes in columns.values() for note in notes}
    for field in PACK_FIELDS:
        for note in columns.get(field, []):
            yield f"{note} ({PACK_LABELS[field]})"
    for note in pack.get("notes", []):
        if note not in cell_notes:
            yield note


class CatalogueStorage:
    def __init__(self):
        self.notes = BackingArray("std::string_view", "catalogue_notes")
        self.details = BackingArray("wiki_detail", "catalogue_details")
        self.icons = BackingArray("wiki_icon", "catalogue_icons")
        self.units = BackingArray("wiki_unit", "catalogue_units")
        self.packs = BackingArray("wiki_pack", "catalogue_packs")
        self.groups = BackingArray("wiki_group", "catalogue_groups")
        self.waves = BackingArray("wiki_wave", "catalogue_waves")

    def render(self):
        # A record may only reference storage declared above it.
        for array in (self.notes, self.details, self.icons, self.units,
                      self.packs, self.groups, self.waves):
            yield from array.render()

    def render_unit(self, unit):
        return record((
            cpp_string(unit["name"]),
            cpp_string(unit["skill"]),
            self.icons.subspan(render_icon(icon) for icon in unit["icons"]),
            self.notes.subspan(cpp_string(note) for note in unit.get("notes", [])),
        ))

    def render_pack(self, pack):
        fields = [cpp_string(pack[field]) for field in PACK_FIELDS]
        fields.append(self.units.subspan(self.render_unit(unit) for unit in pack["units"]))
        fields.append(self.notes.subspan(cpp_string(note) for note in pack_notes(pack)))
        return record(fields)

    def render_group(self, group):
        return record((
            cpp_string(group["id"]),
            flag(group["support"]),
            self.packs.subspan(self.render_pack(pack) for pack in group["packs"]),
            self.notes.subspan(cpp_string(note) for note in group.get("notes", [])),
        ))

    def render_wave(self, wave):
        return record((
            cpp_string(wave["label"]),
            self.groups.subspan(self.render_group(group) for group in wave["groups"]),
        ))

    def render_mission(self, mission):
        identity = ("map_id", "key", "title", "difficulty", "source")
        fields = [cpp_string(mission[field]) for field in identity]
        fields.append(self.details.subspan(strings(pair) for pair in mission.get("details", [])))
        fields.append(self.details.subspan(
            strings((note["section"], note["text"])) for note in mission.get("notes", [])
        ))
        fields.append(self.waves.subspan(self.render_wave(wave) for wave in mission["waves"]))
        return record(fields)


def load_missions(paths):
    by_map = defaultdict(list)
    seen = set()
    for path in paths:
        missions = json.loads(path.read_text(encoding="utf-8-sig"))
        if not isinstance(missions, list):
            raise ValueError(f"{path}: expected an array of missions")
        for mission in missions:
            key = mission["key"]
            map_id = mission["map_id"]
            if not IDENTIFIER.fullmatch(key) or not IDENTIFIER.fullmatch(map_id):
                raise ValueError(f"{path}: invalid map ({map_id!r}) or mission ({key!r})")
            if key in seen:
                raise ValueError(f"{path}: repeated mission {key}")
            if not mission["waves"] or any(not wave["groups"] for wave in mission["waves"]):
                raise ValueError(f"{path}: empty wave schedule for {key}")
            seen.add(key)
            by_map[map_id].append(mission)
    if not seen:
        raise ValueError("the mission catalogue is empty")
    return by_map, len(seen)


def build_catalogue(by_map):
    storage = CatalogueStorage()
    mission_arrays = {
        map_id: [storage.render_mission(mission)
                 for mission in sorted(missions, key=lambda mission: mission["key"])]
        for map_id, missions in sorted(by_map.items())
    }

    yield "// Generated by generate_mission_catalog.py from the Official TF2 Wiki mission tables."
    yield "// Spans refer to static backing arrays and preserve mission, wave and row order."
    yield ""
    yield from storage.render()
    for map_id, missions in mission_arrays.items():
        yield f"constexpr wiki_mission {map_id}_missions[] = {{"
        for mission in missions:
            yield f"    {mission},"
        yield "};"
        yield ""
    yield "constexpr std::span<const wiki_mission> mission_maps[] = {"
    for map_id in mission_arrays:
        yield f"    {map_id}_missions,"
    yield "};"
    yield ""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inputs", nargs="+", type=Path, help="Mission JSON arrays")
    parser.add_argument("-o", "--output", required=True, type=Path, help="Generated C++ include")
    parser.add_argument("--expected-count", type=int, help="Require a complete catalogue of this size")
    args = parser.parse_args()

    try:
        by_map, count = load_missions(args.inputs)
        if args.expected_count is not None and count != args.expected_count:
            raise ValueError(f"expected {args.expected_count} missions, found {count}")
        text = "\n".join(build_catalogue(by_map))
        with args.output.open("w", encoding="ascii", newline="\n") as output:
            output.write(text)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"{error}\n")

    print(f"{count} missions, {len(by_map)} maps -> {args.output}")


if __name__ == "__main__":
    main()
