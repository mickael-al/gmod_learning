#include "sdk.h"
#include "mvm_wave_hud.h"
#include "mvm_mission_schedule.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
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
  const int plan_columns = schedule.next_robots.size() > 3 ? 2 : 1;
  const int plan_rows = schedule.title.empty() ? 0 : 2 + grid_rows(schedule.next_robots.size(), plan_columns);
  const float plan_height = row_height * plan_rows + (plan_rows > 0 ? 4.f : 0.f);
  area.m_h = 63.f + plan_height + enemy_height + (support_rows > 0 ? 20.f + support_rows * row_height : 0.f);
  window.paint();

  const float x = area.m_x + 12.f;
  const float width = area.m_w - 24.f;
  const color foreground(255, 255, 255, alpha);
  const color muted(190, 197, 200, alpha);
  const color giant(238, 195, 126, alpha);
  const color arrival(117, 212, 231, alpha);

  char heading[48];
  if (wave.maximum > 0)
  {
    std::snprintf(heading, sizeof(heading), "Vague %d / %d", wave.current, wave.maximum);
  }
  else
  {
    std::snprintf(heading, sizeof(heading), "Vague %d", wave.current);
  }
  draw.text(draw.fonts.title, {x, area.m_y + 25.f}, heading, foreground, text_align_left);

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
    const std::string mission = std::string(schedule.title) + " - " + std::string(schedule.difficulty);
    draw.text(draw.fonts.main, {x, plan_y}, mission.c_str(), muted, text_align_left);

    std::string status;
    if (wave.between_waves && !schedule.next_group.empty())
    {
      status = "Premiere sous-vague " + std::string(schedule.next_group);
    }
    else if (schedule.current_group.empty())
    {
      status = "Sous-vague indeterminee";
    }
    else if (schedule.next_group.empty())
    {
      status = "Estimee " + std::string(schedule.current_group) + " - fin du planning";
    }
    else if (schedule.next_wave > wave.current)
    {
      status = "Estimee " + std::string(schedule.current_group) + " -> vague " + std::to_string(schedule.next_wave);
    }
    else
    {
      status = "Estimee " + std::string(schedule.current_group) + " -> prevue " + std::string(schedule.next_group);
    }
    draw.text(draw.fonts.main, {x, plan_y + row_height}, status.c_str(), arrival, text_align_left);

    for (std::size_t index = 0; index < schedule.next_robots.size(); ++index)
    {
      char label[80];
      std::snprintf(label, sizeof(label), "%.*s", plan_columns == 2 ? 22 : 42,
                    schedule.next_robots[index].c_str());
      draw.text(draw.fonts.main, {x + static_cast<float>(index % plan_columns) * width / plan_columns,
                                plan_y + (2.f + static_cast<float>(index / plan_columns)) * row_height},
                label, foreground, text_align_left);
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

      draw.text(draw.fonts.main,
                {x + static_cast<float>(index % columns) * column_width,
                 group_y + static_cast<float>(index / columns) * row_height},
                label, just_arrived ? arrival : (enemy.giant ? giant : foreground), text_align_left);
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
      draw.text(draw.fonts.main,
                {x + static_cast<float>(index % columns) * column_width,
                 support_y + (static_cast<float>(index / columns) + 1.f) * row_height},
                label, foreground, text_align_left);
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
  this->add_window("TF2", {18, 75, 310, 66});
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
  if (this->m_windows.empty() || this->m_fade == 0.f)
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
    panel.update(now);
    next_wave_read = now + std::chrono::milliseconds(250);
  }

  mvm_hud::paint_spawn_markers(panel.wave, this->m_open, now);

  auto& window = *this->m_windows.front();
  const int alpha = static_cast<int>(255.f * this->m_fade);
  if (panel.wave.current > 0)
  {
    draw_mvm_panel(this->m_draw, window, panel, alpha);
  }
  else
  {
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
