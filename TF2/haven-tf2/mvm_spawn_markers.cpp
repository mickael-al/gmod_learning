#include "pch.h"
#include "sdk.h"
#include "mvm_wave_hud.h"

#include <algorithm>
#include <array>
#include <cstdio>

namespace
{
  using clock_type = std::chrono::steady_clock;

  constexpr auto sample_period = std::chrono::milliseconds(50);
  constexpr auto observation_window = std::chrono::milliseconds(250);
  constexpr auto marker_lifetime = std::chrono::seconds(10);
  constexpr auto sound_interval = std::chrono::milliseconds(500);
  constexpr int spy_class = 8;

  struct bot_slot
  {
    int user_id = 0;
    int last_counter = -1;
    clock_type::time_point pending_until{};
  };

  struct world_marker
  {
    vector position;
    std::array<char, 32> name{};
    clock_type::time_point expires;
  };

  struct spawn_tracker
  {
    i_net_channel_info* connection = nullptr;
    float connection_age = 0.f;
    int wave = 0;
    bool between_waves = false;
    clock_type::time_point next_sample{};
    clock_type::time_point next_sound{};
    std::vector<bot_slot> slots;
    std::vector<world_marker> markers;
  };

  bool project_visible(const vector& point, int width, int height, vector& screen)
  {
    return math::world_to_screen(point, screen) &&
           screen.m_x >= 0.f && screen.m_x < static_cast<float>(width) &&
           screen.m_y >= 0.f && screen.m_y < static_cast<float>(height);
  }

  bool unobstructed(const vector& camera, const vector& point, c_base_entity* robot)
  {
    ray_t ray(camera, point);
    ray.m_Start.w = 0.f;
    ray.m_Delta.w = 0.f;
    ray.m_StartOffset.w = 0.f;
    ray.m_Extents.w = 0.f;

    trace_filter filter;
    filter.skip = g_cl.m_local;
    trace_t hit{};
    const auto mask = robot ? MASK_VISIBLE_AND_NPCS : MASK_VISIBLE;
    g_interfaces.m_engine_trace->trace_ray(ray, mask, &filter, &hit);
    return !hit.m_allsolid && !hit.m_start_solid &&
           (hit.m_fraction >= 1.f || (robot && hit.m_entity == robot));
  }

  void sample_spawns(spawn_tracker& tracker, const vector& camera, int width, int height,
                     clock_type::time_point now)
  {
    constexpr std::array<const char*, 10> classes = {
      "", "Scout", "Sniper", "Soldier", "Demoman", "Medic", "Heavy", "Pyro", "Spy", "Engineer"
    };
    bool added_marker = false;
    for (std::size_t index = 1; index < tracker.slots.size(); ++index)
    {
      const auto slot = static_cast<int>(index);
      auto& previous = tracker.slots[index];
      player_info_t info{};
      if (!g_interfaces.m_engine->get_player_info(slot, &info) || info.m_user_id <= 0 ||
          !info.m_fake_player || info.m_is_hltv || info.m_is_replay)
      {
        previous = {};
        continue;
      }

      if (previous.user_id != info.m_user_id)
      {
        previous = {};
        previous.user_id = info.m_user_id;
      }

      mvm_hud::robot_spawn_sample sample;
      if (!mvm_hud::read_robot_spawn(slot, sample))
      {
        previous.pending_until = {};
        continue;
      }

      if (sample.counter != previous.last_counter)
      {
        // Le premier releve etablit la reference pour cet utilisateur.
        const bool spawned = previous.last_counter >= 0 && sample.alive_invader;
        previous.pending_until = spawned ? now + observation_window : clock_type::time_point{};
        previous.last_counter = sample.counter;
      }

      if (!sample.alive_invader || now >= previous.pending_until || sample.player_class <= 0 ||
          sample.player_class >= static_cast<int>(classes.size()) || sample.player_class == spy_class)
      {
        continue;
      }

      const auto robot = g_interfaces.m_entity_list->get_entity<c_base_entity>(slot);
      if (!robot)
      {
        continue;
      }

      const vector anchor = robot->get_abs_origin() + vector(0.f, 0.f, sample.giant ? 48.f : 34.f);
      vector screen;
      if (!project_visible(anchor, width, height, screen) || !unobstructed(camera, anchor, robot))
      {
        continue;
      }

      world_marker marker;
      marker.position = anchor;
      marker.expires = now + marker_lifetime;
      std::snprintf(marker.name.data(), marker.name.size(), "%s%s",
                    sample.giant ? "Geant " : "", classes[sample.player_class]);
      tracker.markers.push_back(marker);
      previous.pending_until = {};
      added_marker = true;
    }

    if (added_marker && now >= tracker.next_sound)
    {
      ::MessageBeep(MB_OK);
      tracker.next_sound = now + sound_interval;
    }
  }

  void draw_marker(const world_marker& marker, const vector& camera, int width, int height,
                   clock_type::time_point now)
  {
    vector screen;
    if (!project_visible(marker.position, width, height, screen) ||
        !unobstructed(camera, marker.position, nullptr))
    {
      return;
    }

    const float seconds_left = std::chrono::duration<float>(marker.expires - now).count();
    const int alpha = static_cast<int>(255.f * std::clamp(seconds_left, 0.f, 1.f));
    const auto& draw = g_ui.m_draw;
    const auto font = draw.fonts.main;
    const auto size = draw.get_text_size(marker.name.data(), font);
    const float label_x = screen.m_x + 10.f + size.m_x < static_cast<float>(width)
                            ? screen.m_x + 10.f : screen.m_x - size.m_x - 10.f;

    draw.outlined_rect({screen.m_x - 4.f, screen.m_y - 4.f, 8.f, 8.f}, {117, 212, 231, alpha});
    draw.filled_rect({label_x - 3.f, screen.m_y - size.m_y * 0.5f - 2.f,
                      size.m_x + 6.f, size.m_y + 4.f}, {25, 27, 27, alpha * 3 / 4});
    draw.text(font, {label_x, screen.m_y - size.m_y * 0.5f}, marker.name.data(),
              {230, 246, 250, alpha}, text_align_left);
  }
}

void mvm_hud::paint_spawn_markers(const wave_snapshot& wave, bool enabled, clock_type::time_point now)
{
  static spawn_tracker tracker;
  auto* engine = g_interfaces.m_engine;
  if (!enabled || !wave.has_composition || !wave.has_activity || wave.current <= 0 ||
      !engine || !engine->is_in_game() || !g_interfaces.m_client || !g_interfaces.m_entity_list ||
      !g_interfaces.m_engine_trace || !g_cl.m_local)
  {
    if (tracker.connection)
    {
      tracker = {};
    }
    return;
  }

  auto* connection = engine->get_net_channel_info();
  if (!connection || !connection->IsLoopback() || connection->IsPlayback())
  {
    if (tracker.connection)
    {
      tracker = {};
    }
    return;
  }

  const float connection_age = connection->GetTimeConnected();
  if (tracker.connection != connection || connection_age < tracker.connection_age)
  {
    tracker = {};
    tracker.connection = connection;
  }
  tracker.connection_age = connection_age;

  if (wave.current != tracker.wave || (wave.between_waves && !tracker.between_waves))
  {
    tracker.markers.clear();
    for (auto& slot : tracker.slots)
    {
      slot.pending_until = {};
    }
  }
  tracker.wave = wave.current;
  tracker.between_waves = wave.between_waves;

  std::erase_if(tracker.markers, [now](const world_marker& marker) { return marker.expires <= now; });
  const bool needs_sample = now >= tracker.next_sample;
  if (!needs_sample && tracker.markers.empty())
  {
    return;
  }

  c_view_setup view{};
  int width = 0;
  int height = 0;
  engine->get_screen_size(width, height);
  if (width <= 0 || height <= 0 || !g_interfaces.m_client->get_player_view(view))
  {
    return;
  }

  if (needs_sample)
  {
    const int max_clients = engine->get_max_clients();
    if (max_clients <= 0 || max_clients > 256)
    {
      return;
    }

    tracker.slots.resize(static_cast<std::size_t>(max_clients) + 1);
    sample_spawns(tracker, view.m_origin, width, height, now);
    tracker.next_sample = now + sample_period;
  }

  for (const auto& marker : tracker.markers)
  {
    draw_marker(marker, view.m_origin, width, height, now);
  }
}
