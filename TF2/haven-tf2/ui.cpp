#include "sdk.h"
#include "mvm_wave_hud.h"
#include "mvm_mission_schedule.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <numbers>
#include <span>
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
    schedule.update(next, same_round, now);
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

constexpr std::size_t plan_columns = 4;
constexpr int outside_table = -1;

struct mvm_plan_columns
{
  std::array<float, plan_columns> widths{};
  std::array<float, plan_columns> positions{};
  std::array<const char*, plan_columns> headings{};
  std::size_t count;
  float width;

  explicit mvm_plan_columns(float available) : width(available)
  {
    if (width >= 445.f)
    {
      count = plan_columns;
      const float flexible = width - 224.f;
      widths = {114.f, flexible * 0.53f, 110.f, flexible * 0.47f};
      headings = {"Sous-vague", "Robots", "Lot/Max/Total", "Notes"};
    }
    else if (width >= 333.f)
    {
      count = 3;
      widths = {width * 0.23f, width * 0.49f, width * 0.28f};
      headings = {"Sous-vague", "Robots / donnees", "Notes"};
    }
    else
    {
      count = 2;
      widths = {width * 0.30f, width * 0.70f};
      headings = {"Groupe", "Robots / donnees"};
    }

    for (std::size_t col = 1; col < count; ++col)
    {
      positions[col] = positions[col - 1] + widths[col - 1];
    }
  }

  std::size_t notes_column() const
  {
    return count - 1;
  }
};

using mvm_plan_cells = std::array<std::string, plan_columns>;

struct mvm_plan_line
{
  mvm_plan_cells cells;
  int group = outside_table;
};

void add_plan_cells(std::vector<mvm_plan_line>& lines, const c_ui::draw_t& draw,
                    const mvm_plan_columns& columns, int group, const mvm_plan_cells& cells)
{
  const auto first = lines.size();
  lines.push_back({{}, group});
  for (std::size_t col = 0; col < columns.count; ++col)
  {
    const float width = group == outside_table ? columns.width : columns.widths[col];
    auto wrapped = wrap_mission_text(cells[col], draw, width - 8.f);
    for (std::size_t row = 0; row < wrapped.size(); ++row)
    {
      if (first + row == lines.size())
      {
        lines.push_back({{}, group});
      }
      lines[first + row].cells[col] = std::move(wrapped[row]);
    }
  }
}

void append_plan_text(std::string& cell, std::string_view text)
{
  if (!text.empty())
  {
    if (!cell.empty())
    {
      cell += '\n';
    }
    cell += text;
  }
}

void append_plan_note(std::string& cell, std::string_view note, bool filtered)
{
  if (!filtered)
  {
    append_plan_text(cell, note);
    return;
  }

  constexpr std::string_view keywords[] = {
    "flank", "top right", "spawn", "main", "left", "batebot", "gatebot",
    "arrivee", "arriv\xc3\xa9" "e", "arriv\xc3\x89" "e"
  };
  while (!note.empty())
  {
    const auto newline = note.find('\n');
    const auto line = note.substr(0, newline);
    std::string lower(line);
    for (auto& ch : lower)
    {
      if (ch >= 'A' && ch <= 'Z')
      {
        ch = static_cast<char>(ch - 'A' + 'a');
      }
    }

    if (std::ranges::any_of(keywords, [&lower](std::string_view keyword)
        {
          return lower.find(keyword) != std::string::npos;
        }))
    {
      append_plan_text(cell, line);
    }

    if (newline == std::string_view::npos)
    {
      break;
    }
    note.remove_prefix(newline + 1);
  }
}

std::string plan_values(std::initializer_list<std::string_view> values)
{
  if (std::ranges::none_of(values, [](const auto value) { return !value.empty() && value != "-"; }))
  {
    return {};
  }

  std::string cell;
  for (const auto value : values)
  {
    if (!cell.empty())
    {
      cell += " / ";
    }
    cell += value.empty() ? std::string_view{"-"} : value;
  }
  return cell;
}

void add_plan_lot(std::vector<mvm_plan_line>& lines, const c_ui::draw_t& draw,
                  const mvm_plan_columns& columns, int group, const mvm_hud::mission_lot_summary& lot,
                  bool filter_notes)
{
  const bool wide = columns.count == plan_columns;
  const auto counts = plan_values({lot.batch, lot.max_active, lot.total});
  const auto unit_count = (std::max)(std::size_t{1}, lot.units.size());
  for (std::size_t index = 0; index < unit_count; ++index)
  {
    mvm_plan_cells cells;
    auto& notes = cells[columns.notes_column()];
    const auto* unit = index < lot.units.size() ? &lot.units[index] : nullptr;
    if (unit)
    {
      cells[1] = unit->name;
      if (unit->difficulty.starts_with("PV "))
      {
        cells[1] += " (" + unit->difficulty + ')';
      }
    }

    if (index == 0 && !counts.empty())
    {
      if (wide)
      {
        cells[2] = counts;
      }
      else
      {
        append_plan_text(cells[1], "Lot / Max / Total " + counts);
      }
    }
    if (unit)
    {
      for (const auto note : unit->notes)
      {
        append_plan_note(notes, note, filter_notes);
      }
    }
    if (index == 0)
    {
      for (const auto note : lot.notes)
      {
        append_plan_note(notes, note, filter_notes);
      }
    }
    if (unit || !counts.empty() || !notes.empty())
    {
      add_plan_cells(lines, draw, columns, group, cells);
    }
  }
}

std::string plan_group_caption(const mvm_hud::mission_group_summary& group, bool whole_wave)
{
  if (!whole_wave)
  {
    return group.label;
  }
  if (group.support)
  {
    return group.label.empty() ? "Soutien" : "Soutien " + group.label;
  }
  if (group.current)
  {
    return "Actuelle " + group.label;
  }
  if (group.upcoming)
  {
    return "A venir " + group.label;
  }
  return group.label;
}

std::string plan_overlap_caption(std::span<const std::string_view> groups)
{
  std::string caption;
  for (const auto group : groups)
  {
    if (!caption.empty())
    {
      caption += ", ";
    }
    caption += group;
  }
  if (!caption.empty())
  {
    caption += groups.size() == 1 ? " active" : " actives";
  }
  return caption;
}

struct mvm_plan_view
{
  bool whole_wave = false;
  bool filter_notes = true;
  std::size_t page = 0;
  float wrapped_width = 0.f;
  bool wrapped_whole_wave = false;
  bool wrapped_filter_notes = true;
  std::vector<mvm_hud::mission_group_summary> source;
  std::vector<std::string> diagnostics;
  std::string overlap;
  std::vector<std::string> group_labels;
  std::vector<mvm_plan_line> lines;

  void wrap(std::span<const mvm_hud::mission_group_summary> groups,
            const std::vector<std::string>& details, std::string_view overlap_caption, const c_ui::draw_t& draw,
            const mvm_plan_columns& columns)
  {
    if (wrapped_width == columns.width && wrapped_whole_wave == whole_wave &&
        wrapped_filter_notes == filter_notes &&
        std::ranges::equal(source, groups) && diagnostics == details && overlap == overlap_caption)
    {
      return;
    }
    if (!whole_wave && !std::ranges::equal(source, groups))
    {
      page = 0;
    }
    wrapped_width = columns.width;
    wrapped_whole_wave = whole_wave;
    wrapped_filter_notes = filter_notes;
    source.assign(groups.begin(), groups.end());
    diagnostics = details;
    overlap = overlap_caption;
    group_labels.clear();
    lines.clear();
    for (std::size_t index = 0; index < groups.size(); ++index)
    {
      const auto& group = groups[index];
      const auto first = lines.size();
      const auto row = static_cast<int>(index);
      group_labels.push_back(plan_group_caption(group, whole_wave));
      for (const auto& lot : group.lots)
      {
        add_plan_lot(lines, draw, columns, row, lot, filter_notes);
      }
      if (!group.notes.empty() || group.lots.empty())
      {
        mvm_plan_cells cells;
        if (group.lots.empty())
        {
          for (const auto& robot : group.robots)
          {
            append_plan_text(cells[1], robot);
          }
        }
        for (const auto note : group.notes)
        {
          append_plan_note(cells[columns.notes_column()], note, filter_notes);
        }
        if (group.lots.empty() || !cells[columns.notes_column()].empty())
        {
          add_plan_cells(lines, draw, columns, row, cells);
        }
      }

      auto label = group_labels.back();
      if (index == 0)
      {
        append_plan_text(label, overlap);
      }
      auto caption = wrap_mission_text(label, draw, columns.widths[0] - 8.f);
      for (std::size_t line = 0; line < caption.size(); ++line)
      {
        if (first + line == lines.size())
        {
          lines.push_back({{}, row});
        }
        lines[first + line].cells[0] = std::move(caption[line]);
      }
    }

    if (groups.empty())
    {
      for (const auto& text : details)
      {
        mvm_plan_cells cells;
        cells[0] = text;
        add_plan_cells(lines, draw, columns, outside_table, cells);
      }
    }
  }
};

struct mvm_plan_pages
{
  std::span<const mvm_plan_line> lines;
  std::size_t capacity = 1;

  std::size_t count() const
  {
    return (lines.size() + capacity - 1) / capacity;
  }

  std::span<const mvm_plan_line> at(std::size_t page) const
  {
    if (lines.empty())
    {
      return {};
    }
    const auto first = (std::min)(page, count() - 1) * capacity;
    return lines.subspan(first, (std::min)(capacity, lines.size() - first));
  }
};

void draw_spawn_journal(c_ui::draw_t& draw, const box_t& area, float row_height,
                        std::span<const mvm_hud::spawn_journal_entry> entries,
                        std::chrono::steady_clock::time_point time_origin, bool stacked, int alpha)
{
  const color foreground(239, 248, 251, alpha);
  const color accent(128, 226, 239, alpha);
  const color position_ink(162, 209, 250, alpha);
  const color muted(166, 182, 191, alpha);
  const float x = area.m_x + 8.f;
  const float width = area.m_w - 16.f;
  const bool show_positions = stacked || width >= 345.f;
  const float position_width = (std::min)(245.f, width * 0.53f);
  const float position_x = stacked ? x : x + width - position_width;
  draw.filled_rect({area.m_x, area.m_y, area.m_w, row_height}, {37, 71, 83, alpha});
  const auto title = clip_mission_line("Apparitions recentes", draw, width);
  draw.text(draw.fonts.main, {x, area.m_y + 2.f}, title.c_str(), accent, text_align_left);
  if (show_positions)
  {
    constexpr char heading[] = "Position XYZ";
    const auto heading_width = draw.get_text_size(heading, draw.fonts.main).m_x;
    const float heading_x = stacked ? x + width - heading_width : position_x;
    if (heading_x - x > draw.get_text_size(title.c_str(), draw.fonts.main).m_x + 8.f)
    {
      draw.text(draw.fonts.main, {heading_x, area.m_y + 2.f}, heading, position_ink, text_align_left);
    }
  }
  draw.filled_rect({area.m_x, area.m_y + row_height, area.m_w, area.m_h - row_height},
                   {24, 37, 43, alpha});
  if (entries.empty())
  {
    const auto empty = clip_mission_line("En attente d'une apparition visible", draw, width);
    draw.text(draw.fonts.main, {x, area.m_y + row_height + 2.f}, empty.c_str(), muted, text_align_left);
    return;
  }

  float y = area.m_y + row_height;
  for (const auto& entry : entries)
  {
    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(entry.observed_at - time_origin);
    const auto seconds = static_cast<long long>((std::max)(std::chrono::seconds::zero(), elapsed).count());
    char timestamp[32]{};
    std::snprintf(timestamp, sizeof(timestamp), "[%02lld:%02lld]", seconds / 60, seconds % 60);
    const auto name_x = x + draw.get_text_size(timestamp, draw.fonts.main).m_x + 10.f;
    const auto name_limit = show_positions && !stacked ? position_x - name_x - 8.f : x + width - name_x;
    const auto name = clip_mission_line(entry.name.data(), draw, name_limit);
    const auto time_ink = &entry == &entries.back() ? accent : muted;
    const auto name_ink = entry.giant ? color(231, 173, 250, alpha) : foreground;
    draw.text(draw.fonts.main, {x, y + 2.f}, timestamp, time_ink, text_align_left);
    draw.text(draw.fonts.main, {name_x, y + 2.f}, name.c_str(), name_ink, text_align_left);
    if (show_positions)
    {
      char coordinates[80]{};
      std::snprintf(coordinates, sizeof(coordinates), "%.1f  %.1f  %.1f", entry.x, entry.y, entry.z);
      const auto position = clip_mission_line(coordinates, draw, stacked ? width : position_width);
      draw.text(draw.fonts.main, {position_x, y + (stacked ? row_height : 0.f) + 2.f},
                position.c_str(), position_ink, text_align_left);
    }
    y += stacked ? 2.f * row_height : row_height;
  }
}

void draw_spawn_compass(c_ui::draw_t& draw, const box_t& area, float row_height, bool compact, int alpha)
{
  const auto target = mvm_hud::spawn_compass();
  const color foreground(239, 248, 251, alpha);
  const color accent(128, 226, 239, alpha);
  const color muted(166, 182, 191, alpha);
  const color ring(85, 117, 129, alpha);
  const vector_2d center{area.m_x + 33.f, area.m_y + area.m_h * 0.5f};
  constexpr float radius = 21.f;
  constexpr int segments = 28;
  constexpr float angle_step = 2.f * std::numbers::pi_v<float> / segments;

  draw.filled_rect(area, {24, 37, 43, alpha});
  draw.filled_rect({area.m_x, area.m_y, area.m_w, 1.f}, {69, 105, 118, alpha});
  draw.filled_rect({area.m_x + 64.f, area.m_y + 7.f, 1.f, area.m_h - 14.f}, {56, 83, 94, alpha});
  vector_2d previous{center.m_x + radius, center.m_y};
  for (int segment = 1; segment <= segments; ++segment)
  {
    const float angle = angle_step * static_cast<float>(segment);
    const vector_2d next{center.m_x + std::cos(angle) * radius, center.m_y + std::sin(angle) * radius};
    c_render::line(previous, next, ring);
    previous = next;
  }
  c_render::line({center.m_x - radius, center.m_y}, {center.m_x - radius + 4.f, center.m_y}, ring);
  c_render::line({center.m_x + radius - 4.f, center.m_y}, {center.m_x + radius, center.m_y}, ring);
  c_render::line({center.m_x, center.m_y + radius - 4.f}, {center.m_x, center.m_y + radius}, ring);
  c_render::line({center.m_x, center.m_y - radius - 3.f}, {center.m_x, center.m_y - radius + 4.f}, foreground);

  draw.filled_rect({center.m_x - 1.f, center.m_y - 1.f, 3.f, 3.f}, target.has_bearing ? accent : ring);
  if (target.has_bearing)
  {
    const vector_2d forward{std::sin(target.bearing), -std::cos(target.bearing)};
    const vector_2d tip{center.m_x + forward.m_x * 16.f, center.m_y + forward.m_y * 16.f};
    const vector_2d neck{center.m_x + forward.m_x * 9.f, center.m_y + forward.m_y * 9.f};
    c_render::line(center, tip, accent);
    c_render::line(tip, {neck.m_x - forward.m_y * 4.f, neck.m_y + forward.m_x * 4.f}, accent);
    c_render::line(tip, {neck.m_x + forward.m_y * 4.f, neck.m_y - forward.m_x * 4.f}, accent);
  }

  const float x = area.m_x + 73.f;
  const float y = area.m_y + 5.f;
  const float width = area.m_w - 81.f;
  const std::string_view target_name = target.count > 0 ? target.name.data() :
                                      target.unavailable ? "Cible indisponible" : "Aucune cible";
  const auto name = clip_mission_line(target_name, draw, width);
  const auto count = "Pile " + std::to_string(target.count);
  draw.text(draw.fonts.main, {x, y}, "Boussole", muted, text_align_left);
  draw.text(draw.fonts.main, {x, y + row_height}, name.c_str(), target.count > 0 ? accent : muted, text_align_left);
  if (target.count == 0)
  {
    draw.text(draw.fonts.main, {x, y + 2.f * row_height}, count.c_str(), muted, text_align_left);
    return;
  }

  const auto health = std::to_string(target.health) + " PV";
  const float count_x = compact ? x : x + draw.get_text_size(health.c_str(), draw.fonts.main).m_x + 18.f;
  const float status_y = y + 2.f * row_height;
  draw.text(draw.fonts.main, {x, status_y}, health.c_str(), {170, 234, 187, alpha}, text_align_left);
  draw.text(draw.fonts.main, {count_x, status_y + (compact ? row_height : 0.f)},
            count.c_str(), foreground, text_align_left);
}

vector_2d fit_window_size(const c_window& window, vector_2d natural_size)
{
  const auto preferred = window.preferred_size();
  vector_2d size{preferred.m_x > 0.f ? preferred.m_x : natural_size.m_x,
                 preferred.m_y > 0.f ? preferred.m_y : natural_size.m_y};
  if (!g_interfaces.m_engine)
  {
    return size;
  }

  int width = 0;
  int height = 0;
  g_interfaces.m_engine->get_screen_size(width, height);
  const auto& area = window.m_area;
  constexpr float margin = 12.f;
  if (width > 0)
  {
    const auto available = (std::max)(0.f, static_cast<float>(width) - area.m_x - margin);
    size.m_x = (std::min)(size.m_x, available);
  }
  if (height > 0)
  {
    const auto available = (std::max)(0.f, static_cast<float>(height) - area.m_y - margin);
    size.m_y = size.m_y > 0.f ? (std::min)(size.m_y, available) : available;
  }
  return size;
}

bool draw_mvm_plan(c_ui::draw_t& draw, c_window& window, const mvm_panel_state& panel,
                   mvm_plan_view& view, int alpha, bool read_keys,
                   std::chrono::steady_clock::time_point time_origin)
{
  const auto& schedule = panel.schedule;
  const bool has_pair = !schedule.group_rows[0].label.empty();
  const auto groups = view.whole_wave ? std::span<const mvm_hud::mission_group_summary>{schedule.wave_rows} :
                      has_pair ? std::span<const mvm_hud::mission_group_summary>{schedule.group_rows} :
                      std::span<const mvm_hud::mission_group_summary>{};
  if ((groups.empty() && (!view.whole_wave || schedule.details.empty())) || !g_interfaces.m_engine)
  {
    return false;
  }

  auto& area = window.m_area;
  const auto size = fit_window_size(window, {824.f, 0.f});
  const float panel_width = size.m_x;
  const float panel_height = size.m_y;
  const float row_height = (std::max)(16.f, draw.get_text_size("Aj", draw.fonts.main).m_y + 3.f);
  const float header_top = 66.f;
  const float inset = 12.f;
  const float bottom_padding = 9.f;
  const float data_top = header_top + (groups.empty() ? 0.f : row_height);
  const float panel_padding = data_top + bottom_padding;
  if (panel_width < 200.f || panel_height < panel_padding + row_height)
  {
    return false;
  }

  const mvm_plan_columns columns(panel_width - 2.f * inset);
  const auto overlap = !view.whole_wave && !schedule.observed_group.empty()
      ? plan_overlap_caption(schedule.overlapping_groups) : std::string{};
  view.wrap(groups, schedule.details, overlap, draw, columns);
  if (view.lines.empty())
  {
    return false;
  }

  constexpr float footer_gap = 6.f;
  const bool compact_compass = columns.width < 265.f;
  const float compass_height = (compact_compass ? 4.f : 3.f) * row_height + 8.f;
  const float footer_room = panel_height - panel_padding - 2.f * row_height;
  const bool show_compass = !view.whole_wave && has_pair &&
                            footer_room >= 2.f * footer_gap + 2.f * row_height + compass_height;
  const float compass_block = show_compass ? footer_gap + compass_height : 0.f;
  const float journal_room = footer_room - compass_block - footer_gap;
  const bool show_journal = !view.whole_wave && has_pair && journal_room >= 2.f * row_height;
  float journal_height = 0.f;
  bool stacked_journal = false;
  std::span<const mvm_hud::spawn_journal_entry> journal;
  if (show_journal)
  {
    const auto max_rows = static_cast<std::size_t>(journal_room / row_height) - 1;
    stacked_journal = columns.width - 16.f < 345.f && max_rows >= 2;
    const std::size_t rows_per_entry = stacked_journal ? 2 : 1;
    const auto recent = mvm_hud::spawn_journal();
    journal = recent.last((std::min)(recent.size(), max_rows / rows_per_entry));
    const auto text_rows = (std::max)(std::size_t{1}, journal.size() * rows_per_entry);
    journal_height = footer_gap + static_cast<float>(1 + text_rows) * row_height;
  }

  const auto capacity = static_cast<std::size_t>(
    (panel_height - panel_padding - journal_height - compass_block) / row_height);
  const std::span<const mvm_plan_line> lines = view.lines;
  mvm_plan_pages first_group{lines, capacity};
  mvm_plan_pages second_group;
  if (!view.whole_wave && has_pair && lines.size() > capacity && capacity >= 2)
  {
    // On garde les deux groupes visibles pendant le défilement de leurs détails.
    const auto split = std::ranges::find(lines, 1, &mvm_plan_line::group) - lines.begin();
    first_group.lines = lines.first(static_cast<std::size_t>(split));
    second_group.lines = lines.subspan(first_group.lines.size());
    first_group.capacity = (std::min)(first_group.lines.size(), capacity / 2);
    second_group.capacity = (std::min)(second_group.lines.size(), capacity - first_group.capacity);
    first_group.capacity = (std::min)(first_group.lines.size(), capacity - second_group.capacity);
  }
  const auto page_count = (std::max)(first_group.count(), second_group.count());
  view.page = (std::min)(view.page, page_count - 1);
  if (read_keys && g_input.key_pressed(VK_PRIOR) && view.page > 0)
  {
    --view.page;
  }
  if (read_keys && g_input.key_pressed(VK_NEXT) && view.page + 1 < page_count)
  {
    ++view.page;
  }

  const std::array page_rows = {first_group.at(view.page), second_group.at(view.page)};
  const float data_height = static_cast<float>(page_rows[0].size() + page_rows[1].size()) * row_height;
  const float content_height = panel_padding + data_height + journal_height + compass_block;
  area.m_w = panel_width;
  area.m_h = window.preferred_size().m_y > 0.f ? panel_height : content_height;

  const float x = area.m_x + inset;
  window.paint(groups.empty());
  if (!groups.empty())
  {
    const color background(25, 27, 27, alpha);
    const float top = area.m_y + header_top;
    const float bottom = area.m_y + content_height - bottom_padding;
    draw.filled_rect({area.m_x, area.m_y + c_window::title_height, area.m_w,
                      header_top - c_window::title_height}, background);
    draw.filled_rect({area.m_x, top, inset, bottom - top}, background);
    draw.filled_rect({x + columns.width, top, inset, bottom - top}, background);
    draw.filled_rect({area.m_x, bottom, area.m_w, area.m_y + area.m_h - bottom}, background);
    const float table_end = area.m_y + data_top + data_height;
    if (show_journal)
    {
      draw.filled_rect({x, table_end, columns.width, footer_gap}, background);
    }
    if (show_compass)
    {
      draw.filled_rect({x, table_end + journal_height, columns.width, footer_gap}, background);
    }
  }
  const color foreground(255, 255, 255, alpha);
  const color muted(190, 197, 200, alpha);
  const color accent(117, 212, 231, alpha);
  const color upcoming(255, 203, 121, alpha);
  const color support(163, 209, 250, alpha);
  const std::array<color, plan_columns> column_colors = {
    accent, foreground, {170, 234, 187, alpha}, {179, 212, 230, alpha}
  };
  const auto column_ink = [&](std::size_t col)
  {
    if (columns.count == plan_columns)
    {
      return column_colors[col];
    }
    return col == columns.notes_column() && columns.count > 2 ? column_colors.back() : foreground;
  };
  const auto heading = wave_heading(panel.wave, schedule.wave_label);
  draw.text(draw.fonts.title, {x, area.m_y + 25.f}, heading.c_str(), foreground, text_align_left);
  if (panel.wave.has_composition && panel.wave.initial_enemies > 0)
  {
    const auto remaining = std::to_string(panel.wave.remaining) + " / " +
                           std::to_string(panel.wave.initial_enemies) + " restants";
    const auto remaining_width = draw.get_text_size(remaining.c_str(), draw.fonts.main).m_x;
    const auto title_width = draw.get_text_size(heading.c_str(), draw.fonts.title).m_x;
    if (remaining_width + title_width + 12.f <= columns.width)
    {
      draw.text(draw.fonts.main, {x + columns.width - remaining_width, area.m_y + 27.f},
                remaining.c_str(), muted, text_align_left);
    }

    const auto fraction = std::clamp(static_cast<float>(panel.wave.remaining) /
                                    static_cast<float>(panel.wave.initial_enemies), 0.f, 1.f);
    draw.filled_rect({x, area.m_y + 43.f, columns.width, 2.f}, {65, 69, 73, alpha});
    if (fraction > 0.f)
    {
      draw.filled_rect({x, area.m_y + 43.f, columns.width * fraction, 2.f}, {103, 167, 193, alpha});
    }
  }

  const bool short_navigation = columns.width < 450.f;
  auto navigation = std::string(short_navigation ? "F7" :
                                view.whole_wave ? "F7 Actuelle / suivante" : "F7 Toute la vague");
  if (short_navigation)
  {
    navigation += view.filter_notes ? " | F8 Filtre" : " | F8 Tout";
  }
  else
  {
    navigation += view.filter_notes ? "  |  F8 Notes filtrees" : "  |  F8 Toutes notes";
  }
  if (page_count > 1)
  {
    navigation += "  |  PgUp/PgDn  " + std::to_string(view.page + 1) + "/" + std::to_string(page_count);
  }
  const auto nav_line = clip_mission_line(navigation, draw, columns.width);
  const float nav_width = draw.get_text_size(nav_line.c_str(), draw.fonts.main).m_x;
  const auto nav_y = area.m_y + 47.f;
  draw.text(draw.fonts.main, {x + columns.width - nav_width, nav_y}, nav_line.c_str(), muted, text_align_left);

  const auto mission_width = columns.width - nav_width - 14.f;
  if (mission_width >= 85.f)
  {
    auto title = std::string(schedule.title) + " - " + std::string(schedule.difficulty);
    if (!groups.empty() && !schedule.details.empty() && mission_width >= 350.f)
    {
      title += "  |  " + schedule.details.front();
    }
    const auto mission_line = clip_mission_line(title, draw, mission_width);
    draw.text(draw.fonts.main, {x, nav_y}, mission_line.c_str(), muted, text_align_left);
  }

  if (!groups.empty())
  {
    const auto y = area.m_y + header_top;
    draw.filled_rect({x, y, columns.width, row_height}, {48, 62, 74, alpha});
    for (std::size_t col = 0; col < columns.count; ++col)
    {
      const auto text = clip_mission_line(columns.headings[col], draw, columns.widths[col] - 8.f);
      const auto ink = col == 0 ? accent : column_ink(col);
      draw.text(draw.fonts.main, {x + columns.positions[col] + 4.f, y + 2.f}, text.c_str(),
                ink, text_align_left);
    }
  }

  float y = area.m_y + data_top;
  for (const auto section : page_rows)
  {
    for (std::size_t line = 0; line < section.size(); ++line, y += row_height)
    {
      const auto& row = section[line];
      if (row.group == outside_table)
      {
        draw.text(draw.fonts.main, {x + 4.f, y + 2.f}, row.cells[0].c_str(), muted, text_align_left);
        continue;
      }

      const auto index = static_cast<std::size_t>(row.group);
      const auto& group = groups[index];
      const bool highlight = group.current || (!view.whole_wave && index == 0);
      const bool next = group.upcoming || (!view.whole_wave && index == 1);
      auto fill = index % 2 == 0 ? color(31, 41, 47, alpha) : color(40, 50, 56, alpha);
      auto group_ink = muted;
      if (highlight)
      {
        fill = {29, 59, 67, alpha};
        group_ink = accent;
      }
      else if (next)
      {
        fill = {60, 49, 35, alpha};
        group_ink = upcoming;
      }
      else if (group.support)
      {
        fill = {36, 48, 67, alpha};
        group_ink = support;
      }
      draw.filled_rect({x, y, columns.width, row_height}, fill);
      if (line == 0 || section[line - 1].group != row.group)
      {
        draw.filled_rect({x, y, columns.width, 1.f}, group_ink);
      }

      const bool continuation = line == 0 && &row != lines.data() && (&row - 1)->group == row.group;
      const auto caption = continuation ?
        clip_mission_line(view.group_labels[index], draw, columns.widths[0] - 8.f) : std::string{};
      for (std::size_t col = 0; col < columns.count; ++col)
      {
        const auto& text = col == 0 && continuation ? caption : row.cells[col];
        if (!text.empty())
        {
          const auto ink = col == 0 ? group_ink : column_ink(col);
          draw.text(draw.fonts.main, {x + columns.positions[col] + 4.f, y + 2.f}, text.c_str(),
                    ink, text_align_left);
        }
      }
    }
  }
  for (std::size_t col = 1; !groups.empty() && col < columns.count; ++col)
  {
    draw.filled_rect({x + columns.positions[col], area.m_y + header_top, 1.f,
                      y - area.m_y - header_top}, {77, 93, 107, alpha});
  }
  if (show_journal)
  {
    draw_spawn_journal(draw, {x, y + footer_gap, columns.width, journal_height - footer_gap},
                       row_height, journal, time_origin, stacked_journal, alpha);
  }
  if (show_compass)
  {
    draw_spawn_compass(draw, {x, y + journal_height + footer_gap, columns.width, compass_height},
                       row_height, compact_compass, alpha);
  }
  return true;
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
  const int plan_rows = schedule.title.empty() ? 0 : schedule.catalog_error.empty() ? 1 : 2;
  const float plan_height = row_height * plan_rows + (plan_rows > 0 ? 4.f : 0.f);
  const float content_height = 63.f + plan_height + enemy_height +
                               (support_rows > 0 ? 20.f + support_rows * row_height : 0.f);
  const auto size = fit_window_size(window, {overview_width, content_height});
  area.m_w = size.m_x;
  area.m_h = size.m_y;
  if (area.m_w <= 24.f || area.m_h < c_window::title_height)
  {
    return;
  }
  window.paint();
  if (area.m_h < 52.f)
  {
    return;
  }

  const float x = area.m_x + 12.f;
  const float width = area.m_w - 24.f;
  const color foreground(255, 255, 255, alpha);
  const color muted(190, 197, 200, alpha);
  const color giant(238, 195, 126, alpha);
  const color arrival(117, 212, 231, alpha);
  const auto draw_row = [&](float row_x, float y, const char* text, color ink)
  {
    if (y + row_height <= area.m_y + area.m_h)
    {
      draw.text(draw.fonts.main, {row_x, y}, text, ink, text_align_left);
    }
  };

  const auto heading = wave_heading(wave, schedule.wave_label);
  draw.text(draw.fonts.title, {x, area.m_y + 25.f}, heading.c_str(), foreground, text_align_left);
  if (!schedule.details.empty() && width > 165.f)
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
    draw_row(x, plan_y, mission.c_str(), muted);

    if (!schedule.catalog_error.empty())
    {
      const auto error = clip_mission_line(schedule.catalog_error, draw, width);
      draw_row(x, plan_y + row_height, error.c_str(), arrival);
    }
  }

  const float enemy_y = plan_y + plan_height;
  if (!wave.has_composition || displayed_enemies == 0)
  {
    draw_row(x, enemy_y, wave.has_composition ? "Aucun ennemi restant" : "Detail indisponible", muted);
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
      draw_row(x, group_y, group_names[group], just_arrived ? arrival : muted);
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

      draw_row(x + static_cast<float>(index % columns) * column_width,
               group_y + static_cast<float>(index / columns) * row_height,
               fitted.c_str(), just_arrived ? arrival : (enemy.giant ? giant : foreground));
    }
    group_y += grid_rows(rows.size(), columns) * row_height;
  }

  if (!wave.support.empty())
  {
    const float support_y = enemy_y + enemy_height + 3.f;
    draw_row(x, support_y, "Soutien", muted);
    for (std::size_t index = 0; index < wave.support.size(); ++index)
    {
      char label[64]{};
      std::snprintf(label, sizeof(label), "%.*s", name_limit, wave.support[index].c_str());
      std::ranges::replace(label, '_', ' ');
      const auto fitted = clip_mission_line(label, draw, column_width - 6.f);
      draw_row(x + static_cast<float>(index % columns) * column_width,
               support_y + (static_cast<float>(index / columns) + 1.f) * row_height,
               fitted.c_str(), foreground);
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

void c_ui::set_window_move_mode(bool enabled, bool restore_cursor) {
  if (this->moving_window_ == enabled) {
    return;
  }

  this->moving_window_ = enabled;
  if (!this->m_windows.empty()) {
    this->m_windows.front()->cancel_drag();
  }

  auto* surface = g_interfaces.m_surface;
  if (!surface) {
    return;
  }
  if (enabled) {
    surface->unlock_cursor();
  } else if (restore_cursor && g_cl.m_hwnd && GetForegroundWindow() == g_cl.m_hwnd &&
             g_interfaces.m_engine && g_interfaces.m_engine->is_in_game() &&
             !g_interfaces.m_engine->con_is_visible() && g_interfaces.m_engine_vgui &&
             !g_interfaces.m_engine_vgui->is_game_ui_visible() && g_hooks.m_original.lock_cursor) {
    g_hooks.m_original.lock_cursor(reinterpret_cast<uintptr_t>(surface));
  }
}

void c_ui::on_paint() {
  const auto now = std::chrono::steady_clock::now();
  static const auto time_origin = now;
  this->m_current_time = std::chrono::duration<float>(now - time_origin).count();

  if (g_input.key_pressed(VK_INSERT))
  {
    this->m_open = !this->m_open;
  }

  const bool focused = g_cl.m_hwnd && GetForegroundWindow() == g_cl.m_hwnd;
  if (!this->m_open || !focused || this->m_windows.empty())
  {
    this->set_window_move_mode(false, focused);
  }
  else if (g_input.key_pressed(VK_F6))
  {
    this->set_window_move_mode(!this->moving_window_);
  }

  this->m_fade = this->m_open ? fminf(this->m_fade + 0.01f, 1.f)
                            : fmaxf(this->m_fade - 0.01f, 0.f);
  static auto next_wave_read = now;
  static mvm_panel_state panel;
  static mvm_plan_view plan;
  if (this->m_open && focused && g_input.key_pressed(VK_F8))
  {
    plan.filter_notes = !plan.filter_notes;
    plan.page = 0;
  }
  if (!this->m_open)
  {
    plan.whole_wave = false;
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
      plan.page = 0;
    }
    next_wave_read = now + std::chrono::milliseconds(250);
  }

  mvm_hud::paint_spawn_markers(panel.wave, this->m_open, now);

  if (this->m_fade == 0.f)
  {
    return;
  }

  auto& window = *this->m_windows.front();
  POINT pointer{};
  const bool show_pointer = this->moving_window_ && GetCursorPos(&pointer) &&
                            ScreenToClient(g_cl.m_hwnd, &pointer);
  if (this->moving_window_)
  {
    if (show_pointer)
    {
      g_input.m_mouse_pos = {static_cast<float>(pointer.x), static_cast<float>(pointer.y)};
      window.update();
    }
    else
    {
      window.cancel_drag();
    }
  }
  const int alpha = static_cast<int>(255.f * this->opacity());
  if (panel.wave.current > 0)
  {
    const bool has_details = !panel.schedule.wave_rows.empty() || !panel.schedule.details.empty();
    if (this->m_open && has_details && g_input.key_pressed(VK_F7))
    {
      plan.whole_wave = !plan.whole_wave;
      plan.page = 0;
    }
    if (!draw_mvm_plan(this->m_draw, window, panel, plan, alpha, this->m_open, time_origin))
    {
      draw_mvm_panel(this->m_draw, window, panel, alpha);
    }
  }
  else
  {
    plan.whole_wave = false;
    const auto size = fit_window_size(window, {overview_width, 66.f});
    auto& area = window.m_area;
    area.m_w = size.m_x;
    area.m_h = size.m_y;
    if (area.m_w > 24.f && area.m_h >= c_window::title_height)
    {
      window.paint();
      if (area.m_h >= 50.f)
      {
        const auto text = clip_mission_line(bot_count_text(now), this->m_draw, area.m_w - 24.f);
        this->m_draw.text(this->m_draw.fonts.main, {area.m_x + 12.f, area.m_y + 30.f},
                          text.c_str(), {255, 255, 255, alpha}, text_align_left);
      }
    }
  }

  if (show_pointer)
  {
    const color resize_ink(117, 212, 231, alpha);
    this->m_draw.outlined_rect(window.m_area, resize_ink);
    const auto handle = window.resize_handle();
    const auto right = handle.m_x + handle.m_w - 3.f;
    const auto bottom = handle.m_y + handle.m_h - 3.f;
    for (const float length : {5.f, 9.f})
    {
      if (handle.m_w >= length + 3.f && handle.m_h >= length + 3.f)
      {
        c_render::line({right - length, bottom}, {right, bottom - length}, resize_ink);
      }
    }
    const auto mouse = g_input.m_mouse_pos;
    const color ink(255, 255, 255, 255);
    c_render::line(mouse, {mouse.m_x, mouse.m_y + 12.f}, ink);
    c_render::line(mouse, {mouse.m_x + 8.f, mouse.m_y + 8.f}, ink);
    c_render::line({mouse.m_x, mouse.m_y + 12.f}, {mouse.m_x + 4.f, mouse.m_y + 8.f}, ink);
    c_render::line({mouse.m_x + 4.f, mouse.m_y + 8.f}, {mouse.m_x + 8.f, mouse.m_y + 8.f}, ink);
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
