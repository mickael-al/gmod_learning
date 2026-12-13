#include "sdk.h"
#include "mvm_wave_hud.h"
#include "mvm_mission_schedule.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <utility>

namespace {
const char* bot_count_text(std::chrono::steady_clock::time_point now) {
  static auto next_update = (std::chrono::steady_clock::time_point::min)();
  static char text[48];

  auto* engine = g_interfaces.m_engine;
  if (!engine || !engine->is_in_game()) {
    next_update = (std::chrono::steady_clock::time_point::min)();
    return "Bots connectes : --";
  }

  if (now >= next_update) {
    int bots = 0;
    const int max_clients = engine->get_max_clients();
    for (int slot = 1; slot <= max_clients; ++slot) {
      player_info_t player{};
      if (engine->get_player_info(slot, &player) &&
          player.m_fake_player && !player.m_is_hltv && !player.m_is_replay) {
        ++bots;
      }
    }

    std::snprintf(text, sizeof(text), "Bots connectes : %d", bots);
    next_update = now + std::chrono::milliseconds(500);
  }

  return text;
}

enum mvm_enemy_group
{
  arrived_group,
  expected_group,
  appeared_group,
  other_group,
  mvm_group_count
};

constexpr auto arrival_highlight = std::chrono::seconds(10);
constexpr float overview_width = 310.f;

struct spawn_signal
{
  std::string icon;
  std::chrono::steady_clock::time_point highlight_until;
  bool giant;
};

struct mvm_panel_state
{
  mvm_hud::wave_snapshot wave;
  mvm_hud::mission_schedule schedule;
  std::vector<spawn_signal> seen;
  std::array<std::vector<mvm_hud::enemy_row>, mvm_group_count> groups;

  void update(std::chrono::steady_clock::time_point now)
  {
    auto next = mvm_hud::read();
    const bool same_round = wave.has_composition && next.has_composition &&
                            wave.map_id == next.map_id && wave.mission_id == next.mission_id &&
                            wave.current == next.current && wave.maximum == next.maximum &&
                            wave.initial_enemies == next.initial_enemies && next.remaining <= wave.remaining;
    const bool same_wave = same_round && wave.has_activity && next.has_activity;
    schedule.update(next, same_round);
    if (!same_wave || next.between_waves)
    {
      seen.clear();
    }

    for (const auto& icon : next.active_icons)
    {
      if (find_signal(icon) != seen.end())
      {
        continue;
      }

      const auto enemy = std::ranges::find(next.enemies, icon, &mvm_hud::enemy_row::icon);
      if (enemy == next.enemies.end() || icon == "tank")
      {
        continue;
      }

      // Un type deja signale au premier releve sert de reference.
      const auto until = same_wave ? now + arrival_highlight : now;
      seen.push_back({icon, until, enemy->giant});
    }

    for (auto& group : groups)
    {
      group.clear();
    }

    for (const auto& enemy : next.enemies)
    {
      auto group = other_group;
      if (next.has_activity && enemy.icon != "tank")
      {
        const auto signal = find_signal(enemy.icon);
        if (signal == seen.end())
        {
          group = expected_group;
        }
        else
        {
          group = now < signal->highlight_until ? arrived_group : appeared_group;
        }
      }
      groups[group].push_back(enemy);
    }

    for (const auto& signal : seen)
    {
      if (now < signal.highlight_until &&
          std::ranges::find(next.enemies, signal.icon, &mvm_hud::enemy_row::icon) == next.enemies.end())
      {
        groups[arrived_group].push_back({signal.icon, 0, signal.giant});
      }
    }

    wave = std::move(next);
  }

  std::vector<spawn_signal>::const_iterator find_signal(const std::string& icon) const
  {
    return std::find_if(seen.begin(), seen.end(), [&icon](const auto& signal)
    {
      return signal.icon == icon;
    });
  }
};

int grid_rows(std::size_t item_count, int columns)
{
  return (static_cast<int>(item_count) + columns - 1) / columns;
}

std::string wave_heading(const mvm_hud::wave_snapshot& wave, std::string_view label)
{
  if (label.starts_with("Wave ") || label.starts_with("Vague "))
  {
    label.remove_prefix(label.starts_with("Wave ") ? 5 : 6);
    const auto wiki_number = label.substr(0, label.find_first_not_of("0123456789"));
    if (!wiki_number.empty() && wiki_number != std::to_string(wave.current))
    {
      return "Vague " + std::string(wiki_number);
    }
  }

  auto heading = "Vague " + std::to_string(wave.current);
  if (wave.maximum > 0)
  {
    heading += " / " + std::to_string(wave.maximum);
  }
  return heading;
}

bool utf8_continuation(char ch)
{
  return (static_cast<unsigned char>(ch) & 0xC0) == 0x80;
}

std::size_t fit_mission_line(std::string_view text, const c_ui::draw_t& draw, float width)
{
  // Le rendu Source de ce projet convertit chaque ligne dans un buffer de 128 wchar_t.
  constexpr std::size_t max_render_bytes = 112;
  auto end = (std::min)(text.size(), max_render_bytes);
  while (end > 0 && end < text.size() && utf8_continuation(text[end]))
  {
    --end;
  }

  while (end > 0)
  {
    const auto prefix = std::string(text.substr(0, end));
    if (draw.get_text_size(prefix.c_str(), draw.fonts.main).m_x <= width)
    {
      if (end < text.size() && text[end] != ' ')
      {
        const auto word_end = prefix.find_last_of(' ');
        if (word_end != std::string::npos && word_end > 0)
        {
          return word_end;
        }
      }
      return end;
    }

    const auto word_end = prefix.find_last_of(' ');
    if (word_end != std::string::npos && word_end > 0)
    {
      end = word_end;
    }
    else
    {
      do
      {
        --end;
      } while (end > 0 && utf8_continuation(text[end]));
    }
  }

  if (!text.empty())
  {
    end = 1;
    while (end < text.size() && utf8_continuation(text[end]))
    {
      ++end;
    }
  }
  return end;
}

std::string clip_mission_line(std::string_view text, const c_ui::draw_t& draw, float width)
{
  const auto prefix = fit_mission_line(text, draw, width);
  if (prefix == text.size())
  {
    return std::string(text);
  }

  constexpr char ellipsis[] = "...";
  const float ellipsis_width = draw.get_text_size(ellipsis, draw.fonts.main).m_x;
  if (width <= ellipsis_width)
  {
    return std::string(text.substr(0, prefix));
  }
  auto line = std::string(text.substr(0, fit_mission_line(text, draw, width - ellipsis_width)));
  line += ellipsis;
  return line;
}

std::vector<std::string> wrap_mission_text(std::string_view text, const c_ui::draw_t& draw, float width)
{
  std::vector<std::string> lines;
  while (!text.empty())
  {
    const auto newline = text.find('\n');
    auto rest = text.substr(0, newline);
    if (rest.empty())
    {
      lines.emplace_back();
    }
    while (!rest.empty())
    {
      const auto length = fit_mission_line(rest, draw, width);
      lines.emplace_back(rest.substr(0, length));
      rest.remove_prefix(length);
      while (rest.starts_with(' '))
      {
        rest.remove_prefix(1);
      }
    }
    text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
  }
  return lines;
}

constexpr std::size_t detail_columns = 9;
constexpr float detail_cell_padding = 6.f;
constexpr int ungrouped_detail = -1;

struct mvm_detail_columns
{
  std::array<float, detail_columns> widths{};
  std::array<float, detail_columns> positions{};
  std::size_t count = 2;
  float width;

  explicit mvm_detail_columns(float available) : width(available)
  {
    if (width >= 520.f)
    {
      count = detail_columns;
      widths = {width * 0.17f, width - width * 0.17f - 316.f, 54.f, 38.f,
                44.f, 42.f, 48.f, 48.f, 42.f};
    }
    else
    {
      widths[0] = width * 0.29f;
      widths[1] = width - widths[0];
    }
    for (std::size_t col = 1; col < count; ++col)
    {
      positions[col] = positions[col - 1] + widths[col - 1];
    }
  }
};

struct mvm_detail_line
{
  std::array<std::string, detail_columns> cells;
  int group = ungrouped_detail;
  bool wide = false;
};

void add_detail_cells(std::vector<mvm_detail_line>& lines, const c_ui::draw_t& draw,
                      const mvm_detail_columns& columns, int group,
                      const std::array<std::string_view, detail_columns>& cells)
{
  const auto first = lines.size();
  lines.push_back({{}, group, false});
  for (std::size_t col = 0; col < columns.count; ++col)
  {
    auto text = wrap_mission_text(cells[col], draw, columns.widths[col] - detail_cell_padding);
    for (std::size_t row = 0; row < text.size(); ++row)
    {
      if (first + row == lines.size())
      {
        lines.push_back({{}, group, false});
      }
      lines[first + row].cells[col] = std::move(text[row]);
    }
  }
}

void add_detail_note(std::vector<mvm_detail_line>& lines, const c_ui::draw_t& draw,
                     const mvm_detail_columns& columns, int group, std::string_view note)
{
  const std::size_t col = group == ungrouped_detail ? 0 : 1;
  auto text = wrap_mission_text(note, draw, columns.width - columns.positions[col] - detail_cell_padding);
  for (auto& line : text)
  {
    lines.push_back({{}, group, true});
    lines.back().cells[col] = std::move(line);
  }
}

void add_lot_details(std::vector<mvm_detail_line>& lines, const c_ui::draw_t& draw,
                     const mvm_detail_columns& columns, int group,
                     const mvm_hud::mission_lot_summary& lot)
{
  const bool compact = columns.count == 2;
  const std::array<std::string_view, 6> values = {
    lot.batch, lot.max_active, lot.total, lot.start_delay, lot.interval, lot.credits
  };
  for (std::size_t index = 0; index < lot.units.size(); ++index)
  {
    const auto& unit = lot.units[index];
    const auto name = compact && !unit.difficulty.empty() && unit.difficulty != "-" ?
                      unit.name + " (" + unit.difficulty + ")" : unit.name;
    std::array<std::string_view, detail_columns> cells{};
    cells[1] = name;
    cells[2] = unit.difficulty;
    if (index == 0 && !compact)
    {
      std::ranges::copy(values, cells.begin() + 3);
    }
    add_detail_cells(lines, draw, columns, group, cells);
  }

  if (compact || lot.units.empty())
  {
    constexpr std::array<std::string_view, 6> headings = {
      "Lot", "Max.", "Total", "Dep.", "Intervalle", "Credits"
    };
    std::string counts;
    for (std::size_t index = 0; index < values.size(); ++index)
    {
      if (!values[index].empty() && values[index] != "-")
      {
        if (!counts.empty())
        {
          counts += " | ";
        }
        counts += headings[index];
        counts += ' ';
        counts += values[index];
      }
    }
    if (!counts.empty())
    {
      add_detail_note(lines, draw, columns, group, counts);
    }
  }
  for (const auto& unit : lot.units)
  {
    for (const auto note : unit.notes)
    {
      const auto caption = lot.units.size() > 1 ? unit.name + " - " + std::string(note) :
                           std::string(note);
      add_detail_note(lines, draw, columns, group, caption);
    }
  }
  for (const auto note : lot.notes)
  {
    add_detail_note(lines, draw, columns, group, note);
  }
}

std::string_view group_label(const mvm_hud::mission_group_summary& group, std::size_t index)
{
  if (!group.label.empty())
  {
    return group.label;
  }
  return index == 0 ? "Actuelle" : "Suivante";
}

struct mvm_details_view
{
  bool open = false;
  std::size_t page = 0;
  float wrapped_width = 0.f;
  std::array<std::string, 2> group_headers;
  std::array<mvm_hud::mission_group_summary, 2> group_source;
  std::vector<std::string> source;
  std::vector<mvm_detail_line> lines;

  void wrap(const mvm_hud::mission_schedule& schedule, const c_ui::draw_t& draw,
            const mvm_detail_columns& columns)
  {
    if (columns.width == wrapped_width && group_source == schedule.group_rows &&
        source == schedule.details)
    {
      return;
    }

    wrapped_width = columns.width;
    group_source = schedule.group_rows;
    group_headers = {
      std::string(group_label(schedule.group_rows[0], 0)),
      std::string(group_label(schedule.group_rows[1], 1))
    };
    source = schedule.details;
    lines.clear();
    if (!schedule.group_rows[0].label.empty() || !schedule.group_rows[1].label.empty())
    {
      for (std::size_t index = 0; index < schedule.group_rows.size(); ++index)
      {
        const auto& group = schedule.group_rows[index];
        const auto first = lines.size();
        const auto group_index = static_cast<int>(index);
        for (const auto& lot : group.lots)
        {
          add_lot_details(lines, draw, columns, group_index, lot);
        }
        for (const auto note : group.notes)
        {
          add_detail_note(lines, draw, columns, group_index, note);
        }
        if (first == lines.size())
        {
          if (group.robots.empty())
          {
            add_detail_note(lines, draw, columns, group_index,
                            index == 0 ? "Composition indisponible" : "Fin du planning");
          }
          else
          {
            for (const auto& robot : group.robots)
            {
              add_detail_note(lines, draw, columns, group_index, robot);
            }
          }
        }
        auto label = wrap_mission_text(group_headers[index], draw,
                                       columns.widths[0] - detail_cell_padding);
        for (std::size_t row = 0; row < label.size(); ++row)
        {
          if (first + row == lines.size())
          {
            lines.push_back({{}, group_index, false});
          }
          lines[first + row].cells[0] = std::move(label[row]);
        }
      }
    }
    for (const auto& detail : source)
    {
      add_detail_note(lines, draw, columns, ungrouped_detail, detail);
    }
  }
};

bool draw_mvm_details(c_ui::draw_t& draw, c_window& window, const mvm_panel_state& panel,
                      mvm_details_view& details, int alpha, bool read_keys)
{
  const auto& schedule = panel.schedule;
  const bool has_groups = !schedule.group_rows[0].label.empty() || !schedule.group_rows[1].label.empty();
  if (!details.open || (!has_groups && schedule.details.empty()) || !g_interfaces.m_engine)
  {
    return false;
  }

  int screen_width = 0;
  int screen_height = 0;
  g_interfaces.m_engine->get_screen_size(screen_width, screen_height);
  auto& area = window.m_area;
  const float panel_width = (std::min)(710.f, static_cast<float>(screen_width) - area.m_x - 12.f);
  const float panel_height = (std::min)(470.f, static_cast<float>(screen_height) - area.m_y - 12.f);
  const float row_height = (std::max)(17.f, draw.get_text_size("Aj", draw.fonts.main).m_y + 3.f);
  const float panel_padding = 78.f + (has_groups ? row_height : 0.f);
  if (panel_width < 200.f || panel_height < panel_padding + row_height)
  {
    return false;
  }

  const mvm_detail_columns columns(panel_width - 24.f);
  details.wrap(schedule, draw, columns);
  if (details.lines.empty())
  {
    return false;
  }
  const auto rows = static_cast<std::size_t>((panel_height - panel_padding) / row_height);
  const auto pages = (details.lines.size() + rows - 1) / rows;
  details.page = (std::min)(details.page, pages - 1);
  if (read_keys && g_input.key_pressed(VK_PRIOR) && details.page > 0)
  {
    --details.page;
  }
  if (read_keys && g_input.key_pressed(VK_NEXT) && details.page + 1 < pages)
  {
    ++details.page;
  }

  const auto first = details.page * rows;
  const auto last = (std::min)(first + rows, details.lines.size());
  area.m_w = panel_width;
  area.m_h = panel_padding + static_cast<float>(last - first) * row_height;
  window.paint();

  const float x = area.m_x + 12.f;
  const color foreground(255, 255, 255, alpha);
  const color muted(190, 197, 200, alpha);
  const auto heading = wave_heading(panel.wave, schedule.wave_label);
  draw.text(draw.fonts.title, {x, area.m_y + 25.f}, heading.c_str(), foreground, text_align_left);
  const auto navigation = "F7 Apercu | PgUp/PgDn | " + std::to_string(details.page + 1) +
                          "/" + std::to_string(pages);
  const auto nav_line = clip_mission_line(navigation, draw, columns.width);
  draw.text(draw.fonts.main, {x, area.m_y + 47.f}, nav_line.c_str(), muted, text_align_left);

  const bool show_header = details.lines[first].group != ungrouped_detail;
  const float table_y = area.m_y + 65.f;
  if (show_header)
  {
    constexpr std::array<const char*, detail_columns> headings = {
      "Groupe", "Unites", "Niv.", "Lot", "Max", "Total", "Dep.", "Int.", "Cr."
    };
    draw.filled_rect({x, table_y, columns.width, row_height}, {52, 62, 69, alpha});
    for (std::size_t col = 0; col < columns.count; ++col)
    {
      draw.text(draw.fonts.main, {x + columns.positions[col] + 3.f, table_y + 2.f}, headings[col],
                foreground, text_align_left);
    }
  }

  for (auto line = first; line < last; ++line)
  {
    const auto& row = details.lines[line];
    const float y = table_y + (show_header ? row_height : 0.f) + static_cast<float>(line - first) * row_height;
    if (row.group == ungrouped_detail)
    {
      draw.text(draw.fonts.main, {x + 3.f, y + 2.f}, row.cells[0].c_str(), muted, text_align_left);
      continue;
    }
    const auto shade = row.group == 0 ? color(34, 43, 46, alpha) : color(38, 48, 52, alpha);
    draw.filled_rect({x, y, columns.width, row_height}, shade);
    const bool begins_group = line == first || details.lines[line - 1].group != row.group;
    if (begins_group)
    {
      draw.filled_rect({x, y, columns.width, 1.f}, {74, 103, 113, alpha});
    }
    const auto visible_columns = row.wide ? std::size_t{2} : columns.count;
    for (std::size_t col = 0; col < visible_columns; ++col)
    {
      const auto* label = &row.cells[col];
      std::string continuation;
      if (col == 0 && line == first && row.cells[col].empty())
      {
        continuation = clip_mission_line(details.group_headers[row.group], draw,
                                         columns.widths[0] - detail_cell_padding);
        label = &continuation;
      }
      if (!label->empty())
      {
        const auto ink = col == 0 ? color(117, 212, 231, alpha) : row.wide ? muted : foreground;
        draw.text(draw.fonts.main, {x + columns.positions[col] + 3.f, y + 2.f}, label->c_str(),
                  ink, text_align_left);
      }
    }
  }
  return true;
}

std::string summarize_group(const mvm_hud::mission_group_summary& group, std::size_t index,
                            const c_ui::draw_t& draw, float width)
{
  auto line = std::string(group_label(group, index));
  if (group.label.empty())
  {
    line += index == 0 ? " - composition indisponible" : " - fin du planning";
  }
  for (std::size_t robot = 0; robot < group.robots.size(); ++robot)
  {
    const auto candidate = line + (robot == 0 ? " - " : ", ") + group.robots[robot];
    const auto remaining = group.robots.size() - robot - 1;
    const auto suffix = remaining > 0 ? " +" + std::to_string(remaining) : std::string{};
    const auto full = candidate + suffix;
    if (fit_mission_line(full, draw, width) != full.size())
    {
      if (robot == 0)
      {
        const auto suffix_width = draw.get_text_size(suffix.c_str(), draw.fonts.main).m_x;
        return clip_mission_line(candidate, draw, width - suffix_width) + suffix;
      }
      return clip_mission_line(line + " +" + std::to_string(remaining + 1), draw, width);
    }
    line = candidate;
  }
  return clip_mission_line(line, draw, width);
}

void draw_mvm_panel(c_ui::draw_t& draw, c_window& window, const mvm_panel_state& panel, int alpha)
{
  const auto& wave = panel.wave;
  std::size_t displayed_enemies = 0;
  for (const auto& group : panel.groups)
  {
    displayed_enemies += group.size();
  }
  const int columns = (displayed_enemies > 8 || wave.support.size() > 8) ? 2 : 1;
  const std::array<const char*, mvm_group_count> group_names = {
    "Arrivee signalee", "Types encore attendus", "Types deja apparus",
    wave.has_activity ? "Autres ennemis" : nullptr
  };
  const int support_rows = grid_rows(wave.support.size(), columns);

  int enemy_rows = 0;
  for (std::size_t group = 0; group < panel.groups.size(); ++group)
  {
    if (!panel.groups[group].empty())
    {
      enemy_rows += grid_rows(panel.groups[group].size(), columns) + (group_names[group] ? 1 : 0);
    }
  }

  auto& area = window.m_area;
  constexpr float row_height = 17.f;
  const float enemy_height = row_height * (std::max)(enemy_rows, 1);
  const auto& schedule = panel.schedule;
  const bool has_groups = !schedule.group_rows[0].label.empty() || !schedule.group_rows[1].label.empty();
  const int plan_rows = schedule.title.empty() ? 0 : has_groups ? 3 : 2;
  const float plan_height = row_height * plan_rows + (plan_rows > 0 ? 4.f : 0.f);
  area.m_w = has_groups ? 410.f : overview_width;
  if (g_interfaces.m_engine)
  {
    int screen_width = 0;
    int screen_height = 0;
    g_interfaces.m_engine->get_screen_size(screen_width, screen_height);
    const float available = static_cast<float>(screen_width) - area.m_x - 12.f;
    if (available > 24.f)
    {
      area.m_w = (std::min)(area.m_w, available);
    }
  }
  area.m_h = 63.f + plan_height + enemy_height + (support_rows > 0 ? 20.f + support_rows * row_height : 0.f);
  window.paint();

  const float x = area.m_x + 12.f;
  const float width = area.m_w - 24.f;
  const color foreground(255, 255, 255, alpha);
  const color muted(190, 197, 200, alpha);
  const color giant(238, 195, 126, alpha);
  const color arrival(117, 212, 231, alpha);

  const auto heading = wave_heading(wave, schedule.wave_label);
  draw.text(draw.fonts.title, {x, area.m_y + 25.f}, heading.c_str(), foreground, text_align_left);
  if ((has_groups || !schedule.details.empty()) && width > 165.f)
  {
    constexpr char detail_hint[] = "F7 Details";
    const float hint_width = draw.get_text_size(detail_hint, draw.fonts.main).m_x;
    draw.text(draw.fonts.main, {x + width - hint_width, area.m_y + 27.f}, detail_hint,
              muted, text_align_left);
  }

  if (wave.has_composition && wave.initial_enemies > 0)
  {
    const float fraction = std::clamp(static_cast<float>(wave.remaining) /
                                          static_cast<float>(wave.initial_enemies),
                                      0.f, 1.f);
    draw.filled_rect({x, area.m_y + 46.f, width, 5.f}, {65, 69, 73, alpha});
    if (fraction > 0.f)
    {
      draw.filled_rect({x, area.m_y + 46.f, width * fraction, 5.f}, {103, 167, 193, alpha});
    }
  }

  const float plan_y = area.m_y + 59.f;
  if (plan_rows > 0)
  {
    const auto mission = clip_mission_line(std::string(schedule.title) + " - " +
                                          std::string(schedule.difficulty), draw, width);
    draw.text(draw.fonts.main, {x, plan_y}, mission.c_str(), muted, text_align_left);

    if (!schedule.catalog_error.empty())
    {
      const auto error = clip_mission_line(schedule.catalog_error, draw, width);
      draw.text(draw.fonts.main, {x, plan_y + row_height}, error.c_str(), arrival, text_align_left);
    }
    else if (has_groups)
    {
      for (std::size_t index = 0; index < schedule.group_rows.size(); ++index)
      {
        const auto line = summarize_group(schedule.group_rows[index], index, draw, width);
        draw.text(draw.fonts.main, {x, plan_y + static_cast<float>(index + 1) * row_height},
                  line.c_str(), index == 0 ? arrival : foreground, text_align_left);
      }
    }
  }

  const float enemy_y = plan_y + plan_height;
  if (!wave.has_composition || displayed_enemies == 0)
  {
    draw.text(draw.fonts.main, {x, enemy_y},
              wave.has_composition ? "Aucun ennemi restant" : "Detail indisponible",
              muted, text_align_left);
  }

  const float column_width = width / static_cast<float>(columns);
  const int name_limit = columns == 2 ? 18 : 40;
  float group_y = enemy_y;
  for (std::size_t group = 0; group < panel.groups.size(); ++group)
  {
    const auto& rows = panel.groups[group];
    if (rows.empty())
    {
      continue;
    }

    const bool just_arrived = group == arrived_group;
    if (group_names[group])
    {
      draw.text(draw.fonts.main, {x, group_y}, group_names[group], just_arrived ? arrival : muted,
                text_align_left);
      group_y += row_height;
    }

    for (std::size_t index = 0; index < rows.size(); ++index)
    {
      const auto& enemy = rows[index];
      const char* giant_prefix = enemy.giant ? "Geant " : "";
      char label[80]{};
      if (enemy.remaining > 0)
      {
        std::snprintf(label, sizeof(label), "%d x %s%.*s", enemy.remaining, giant_prefix,
                      enemy.giant ? name_limit - 6 : name_limit, enemy.icon.c_str());
      }
      else
      {
        std::snprintf(label, sizeof(label), "%s%.*s - 0 restant", giant_prefix,
                      enemy.giant ? name_limit - 6 : name_limit, enemy.icon.c_str());
      }
      std::ranges::replace(label, '_', ' ');
      const auto fitted = clip_mission_line(label, draw, column_width - 6.f);

      draw.text(draw.fonts.main,
                {x + static_cast<float>(index % columns) * column_width,
                 group_y + static_cast<float>(index / columns) * row_height},
                fitted.c_str(), just_arrived ? arrival : (enemy.giant ? giant : foreground), text_align_left);
    }
    group_y += grid_rows(rows.size(), columns) * row_height;
  }

  if (!wave.support.empty())
  {
    const float support_y = enemy_y + enemy_height + 3.f;
    draw.text(draw.fonts.main, {x, support_y}, "Soutien", muted, text_align_left);
    for (std::size_t index = 0; index < wave.support.size(); ++index)
    {
      char label[64]{};
      std::snprintf(label, sizeof(label), "%.*s", name_limit, wave.support[index].c_str());
      std::ranges::replace(label, '_', ' ');
      const auto fitted = clip_mission_line(label, draw, column_width - 6.f);
      draw.text(draw.fonts.main,
                {x + static_cast<float>(index % columns) * column_width,
                 support_y + (static_cast<float>(index / columns) + 1.f) * row_height},
                fitted.c_str(), foreground, text_align_left);
    }
  }
}
} // namespace

void key_bind_t::update() {
  type = std::clamp(type, 0, static_cast<int>(this->key_bind_types_.size()));

  switch (type) {
    case key_bind_type_always:
      enabled = true;
      break;
    case key_bind_type_hold:
      enabled = g_input.key_down(key);
      break;
    case key_bind_type_toggle: {
      if (g_input.key_pressed_prestine(key))
        enabled = !enabled;
    } break;
    case key_bind_type_off_key:
      enabled = !GetAsyncKeyState(key);
      break;
    default:
      enabled = true;
      break;
  }
}

void c_ui::init() {
  this->m_draw.init();
  this->add_window("TF2", {18, 75, overview_width, 66});
}

void c_ui::on_paint() {
  const auto now = std::chrono::steady_clock::now();
  static const auto time_origin = now;
  this->m_current_time = std::chrono::duration<float>(now - time_origin).count();

  if (g_input.key_pressed(VK_INSERT))
  {
    this->m_open = !this->m_open;
  }

  this->m_fade = this->m_open ? fminf(this->m_fade + 0.01f, 1.f)
                            : fmaxf(this->m_fade - 0.01f, 0.f);
  static auto next_wave_read = now;
  static mvm_panel_state panel;
  static mvm_details_view details;
  if (!this->m_open)
  {
    details.open = false;
  }
  if (this->m_windows.empty())
  {
    if (panel.wave.current > 0)
    {
      panel = {};
    }
    next_wave_read = now;
    mvm_hud::paint_spawn_markers(panel.wave, false, now);
    return;
  }

  if (now >= next_wave_read)
  {
    const auto previous_title = panel.schedule.title;
    const int previous_wave = panel.wave.current;
    panel.update(now);
    if (previous_title != panel.schedule.title || previous_wave != panel.wave.current)
    {
      details.page = 0;
    }
    next_wave_read = now + std::chrono::milliseconds(250);
  }

  mvm_hud::paint_spawn_markers(panel.wave, this->m_open, now);

  if (this->m_fade == 0.f)
  {
    return;
  }

  auto& window = *this->m_windows.front();
  const int alpha = static_cast<int>(255.f * this->m_fade);
  if (panel.wave.current > 0)
  {
    const bool has_details = !panel.schedule.details.empty() || !panel.schedule.group_rows[0].label.empty() ||
                             !panel.schedule.group_rows[1].label.empty();
    if (this->m_open && has_details && g_input.key_pressed(VK_F7))
    {
      details.open = !details.open;
      details.page = 0;
    }
    if (!draw_mvm_details(this->m_draw, window, panel, details, alpha, this->m_open))
    {
      draw_mvm_panel(this->m_draw, window, panel, alpha);
    }
  }
  else
  {
    details.open = false;
    window.m_area.m_w = overview_width;
    window.m_area.m_h = 66.f;
    window.paint();

    const auto& area = window.m_area;
    this->m_draw.text(this->m_draw.fonts.main, {area.m_x + 12.f, area.m_y + 30.f},
                      bot_count_text(now), {255, 255, 255, alpha}, text_align_left);
  }
}

std::shared_ptr<c_window> c_ui::add_window(const char* name, box_t area) {
  auto window = std::make_shared<c_window>(name, area);

  // place our window into the list.
  this->m_windows.emplace_back(window);

  return window;
}

void c_ui::draw_t::init() {
  // init draw functions.
  this->filled_rect   = c_render::filled_rect;
  this->outlined_rect = c_render::outlined_rect;
  this->text          = c_render::text;
  this->get_text_size = c_render::get_text_size;

  // init fonts.
  this->fonts.main    = g_render.m_fonts.menu.main;
  this->fonts.title   = g_render.m_fonts.menu.title;
  this->fonts.tabs    = g_render.m_fonts.menu.tabs;
  this->fonts.tooltip = g_render.m_fonts.menu.tooltip;
}
