#include "pch.h"
#include "sdk.h"
#include "mvm_wave_hud.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string_view>

namespace
{
  using clock_type = std::chrono::steady_clock;

  constexpr auto sample_period = std::chrono::milliseconds(50);
  constexpr auto observation_window = std::chrono::milliseconds(250);
  constexpr auto marker_lifetime = std::chrono::seconds(10);
  constexpr auto sound_interval = std::chrono::milliseconds(500);
  constexpr int max_player_slots = 256;
  constexpr int spy_class = 8;

  struct bot_slot
  {
    int user_id = 0;
    int last_counter = -1;
    int player_class = 0;
    bool giant = false;
    bool alive = false;
    bool confirms_alive = false;
    bool pending_spawn = false;
    bool pending_observation = false;
    clock_type::time_point pending_until{};
  };

  struct world_marker
  {
    vector position;
    std::array<char, 32> name{};
    clock_type::time_point expires;
  };

  struct tracked_robot
  {
    std::size_t slot;
    int user_id;
  };

  struct spawn_tracker
  {
    i_net_channel_info* connection = nullptr;
    float connection_age = 0.f;
    std::string map_id;
    std::string mission_id;
    int wave = 0;
    int maximum = 0;
    int initial_enemies = 0;
    std::int64_t remaining = 0;
    bool between_waves = false;
    bool has_sampled = false;
    clock_type::time_point next_sample{};
    clock_type::time_point next_sound{};
    std::vector<bot_slot> slots;
    std::vector<mvm_hud::observed_spawn> observations;
    std::vector<world_marker> markers;
    std::array<mvm_hud::spawn_journal_entry, 5> journal{};
    std::size_t journal_size = 0;
    std::vector<tracked_robot> compass_robots;
    mvm_hud::compass_target compass;
    vector compass_origin;
  };

  spawn_tracker tracker;

  bool parse_decimal(std::string_view text, unsigned& value)
  {
    if (text.empty())
    {
      return false;
    }

    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
  }

  bool local_server_address(std::string_view address)
  {
    if (address == "::1" || address == "[::1]")
    {
      return true;
    }

    const auto colon = address.rfind(':');
    if (colon != std::string_view::npos)
    {
      unsigned port = 0;
      if (!parse_decimal(address.substr(colon + 1), port) || port == 0 || port > 65535)
      {
        return false;
      }
      address = address.substr(0, colon);
    }
    if (address == "[::1]")
    {
      return true;
    }

    std::array<unsigned, 4> octets{};
    for (std::size_t index = 0; index < octets.size(); ++index)
    {
      const auto dot = address.find('.');
      const bool last_octet = index + 1 == octets.size();
      const auto part = address.substr(0, dot);
      if (last_octet != (dot == std::string_view::npos) || part.size() > 3 ||
          (part.size() > 1 && part.front() == '0') ||
          !parse_decimal(part, octets[index]) || octets[index] > 255)
      {
        return false;
      }
      if (!last_octet)
      {
        address.remove_prefix(dot + 1);
      }
    }

    const auto first = octets[0];
    const auto second = octets[1];
    return first == 127 || first == 10 ||
           (first == 172 && second >= 16 && second <= 31) ||
           (first == 192 && second == 168);
  }

  i_net_channel_info* local_connection()
  {
    auto* engine = g_interfaces.m_engine;
    if (!engine || !g_interfaces.m_entity_list || !engine->is_in_game())
    {
      return nullptr;
    }

    auto* connection = engine->get_net_channel_info();
    if (!connection || connection->IsPlayback())
    {
      return nullptr;
    }
    if (connection->IsLoopback())
    {
      return connection;
    }

    // Un serveur dédié local utilise une connexion IP normale.
    const auto* address = connection->GetAddress();
    return address && local_server_address(address) ? connection : nullptr;
  }

  bool matches_wave(const mvm_hud::wave_snapshot& wave)
  {
    return tracker.map_id == wave.map_id && tracker.mission_id == wave.mission_id &&
           tracker.wave == wave.current && tracker.maximum == wave.maximum &&
           tracker.initial_enemies == wave.initial_enemies;
  }

  void clear_markers()
  {
    tracker.markers.clear();
    for (auto& slot : tracker.slots)
    {
      slot.pending_until = {};
    }
  }

  void add_observation(const std::string& icon)
  {
    if (icon.empty())
    {
      return;
    }

    const auto observed = std::ranges::find(tracker.observations, icon, &mvm_hud::observed_spawn::icon);
    if (observed != tracker.observations.end())
    {
      ++observed->count;
    }
    else
    {
      tracker.observations.push_back({icon, 1});
    }
  }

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

  std::array<char, 32> robot_name(const bot_slot& slot)
  {
    constexpr std::array<const char*, 10> classes = {
      "Robot", "Scout", "Sniper", "Soldier", "Demoman", "Medic", "Heavy", "Pyro", "Spy", "Engineer"
    };
    const auto index = static_cast<std::size_t>(slot.player_class);
    std::array<char, 32> name{};
    std::snprintf(name.data(), name.size(), "%s%s", slot.giant ? "Geant " : "",
                  index < classes.size() ? classes[index] : classes[0]);
    return name;
  }

  void record_spawn(std::size_t index, bot_slot& slot, clock_type::time_point now)
  {
    const auto robot = g_interfaces.m_entity_list->get_entity<c_base_entity>(static_cast<int>(index));
    if (!robot)
    {
      return;
    }

    const vector origin = robot->get_abs_origin();
    if (tracker.journal_size == tracker.journal.size())
    {
      std::shift_left(tracker.journal.begin(), tracker.journal.end(), 1);
      --tracker.journal_size;
    }
    tracker.journal[tracker.journal_size++] = {
      now, robot_name(slot), origin.m_x, origin.m_y, origin.m_z, slot.giant
    };
    std::erase_if(tracker.compass_robots, [index](const tracked_robot& tracked)
    {
      return tracked.slot == index;
    });
    tracker.compass_robots.push_back({index, slot.user_id});
    slot.pending_spawn = false;
    slot.pending_until = now + observation_window;
  }

  void sample_spawns(clock_type::time_point now)
  {
    const bool announce = tracker.has_sampled || tracker.between_waves;
    for (std::size_t index = 1; index < tracker.slots.size(); ++index)
    {
      const auto slot = static_cast<int>(index);
      auto& previous = tracker.slots[index];
      previous.confirms_alive = false;
      player_info_t info{};
      const bool has_player_info = g_interfaces.m_engine->get_player_info(slot, &info);
      if (has_player_info && (!info.m_fake_player || info.m_is_hltv || info.m_is_replay))
      {
        previous = {};
        continue;
      }

      const bool confirmed_fake_player = has_player_info && info.m_user_id > 0;
      if (confirmed_fake_player && previous.user_id != info.m_user_id)
      {
        if (previous.user_id == 0)
        {
          const auto tracked = std::ranges::find(tracker.compass_robots, index, &tracked_robot::slot);
          if (tracked != tracker.compass_robots.end())
          {
            tracked->user_id = info.m_user_id;
          }
        }
        else
        {
          previous = {};
        }
        previous.user_id = info.m_user_id;
      }

      mvm_hud::robot_spawn_sample sample;
      if (!mvm_hud::read_robot_spawn(slot, sample, confirmed_fake_player))
      {
        continue;
      }

      const bool changed_counter = sample.counter >= 0 && previous.last_counter >= 0 &&
                                   sample.counter != previous.last_counter;
      if (sample.counter >= 0)
      {
        previous.last_counter = sample.counter;
      }
      if (!sample.alive_invader)
      {
        previous.alive = false;
        previous.pending_spawn = false;
        previous.pending_observation = false;
        previous.pending_until = {};
        continue;
      }

      const bool spawned = !previous.alive || changed_counter;
      if (spawned)
      {
        previous.pending_spawn = announce;
        previous.pending_observation = announce;
        previous.pending_until = {};
      }
      previous.alive = true;
      previous.confirms_alive = true;
      if (spawned || sample.player_class > 0)
      {
        previous.player_class = sample.player_class;
      }
      previous.giant = sample.giant;
      if (!tracker.between_waves)
      {
        if (previous.pending_observation && !sample.icon.empty())
        {
          add_observation(sample.icon);
          previous.pending_observation = false;
        }
        if (previous.pending_spawn)
        {
          record_spawn(index, previous, now);
        }
      }
    }
    tracker.has_sampled = true;
  }

  void prune_compass_robots()
  {
    std::erase_if(tracker.compass_robots, [](const tracked_robot& robot)
    {
      if (robot.slot >= tracker.slots.size())
      {
        return true;
      }

      const auto& slot = tracker.slots[robot.slot];
      return !slot.alive || slot.user_id != robot.user_id;
    });
  }

  void sample_compass_target()
  {
    tracker.compass = {};
    if (tracker.between_waves)
    {
      return;
    }

    bool has_unavailable_robot = false;
    const auto sample_robot = [&](std::size_t index)
    {
      const auto& slot = tracker.slots[index];
      if (!slot.alive)
      {
        return;
      }

      const auto robot = slot.confirms_alive
          ? g_interfaces.m_entity_list->get_entity<c_base_entity>(static_cast<int>(index)) : nullptr;
      if (!robot)
      {
        has_unavailable_robot = true;
        return;
      }

      const int health = robot->get_health();
      if (health <= 0)
      {
        return;
      }
      if (tracker.compass.count == 0)
      {
        tracker.compass.name = robot_name(slot);
        tracker.compass.health = health;
        tracker.compass_origin = robot->get_abs_origin();
      }
      ++tracker.compass.count;
    };

    std::array<bool, max_player_slots + 1> recorded_slots{};
    for (auto entry = tracker.compass_robots.rbegin(); entry != tracker.compass_robots.rend(); ++entry)
    {
      recorded_slots[entry->slot] = true;
      sample_robot(entry->slot);
    }

    // Les robots déjà présents au premier relevé complètent les apparitions enregistrées.
    for (std::size_t index = 1; index < tracker.slots.size(); ++index)
    {
      if (!recorded_slots[index])
      {
        sample_robot(index);
      }
    }
    tracker.compass.unavailable = tracker.compass.count == 0 && has_unavailable_robot;
  }

  void orient_compass(float yaw)
  {
    tracker.compass.has_bearing = false;
    if (tracker.compass.count == 0)
    {
      return;
    }

    const vector player = g_cl.m_local->get_abs_origin();
    const float dx = tracker.compass_origin.m_x - player.m_x;
    const float dy = tracker.compass_origin.m_y - player.m_y;
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(yaw) ||
        (dx == 0.f && dy == 0.f))
    {
      return;
    }

    constexpr float pi = std::numbers::pi_v<float>;
    const float view_bearing = yaw * (pi / 180.f);
    // Le lacet Source tourne vers la gauche quand il augmente.
    tracker.compass.bearing = std::remainder(view_bearing - std::atan2(dy, dx), 2.f * pi);
    tracker.compass.has_bearing = true;
  }

  void mark_spawns(const vector& camera, int width, int height, clock_type::time_point now)
  {
    bool added_marker = false;
    for (std::size_t index = 1; index < tracker.slots.size(); ++index)
    {
      auto& previous = tracker.slots[index];
      const int player_class = previous.player_class;
      if (!previous.confirms_alive || now >= previous.pending_until ||
          player_class < 1 || player_class > 9 || player_class == spy_class)
      {
        continue;
      }

      const auto robot = g_interfaces.m_entity_list->get_entity<c_base_entity>(static_cast<int>(index));
      if (!robot)
      {
        continue;
      }

      const vector origin = robot->get_abs_origin();
      const vector anchor = origin + vector(0.f, 0.f, previous.giant ? 48.f : 34.f);
      vector screen;
      if (!project_visible(anchor, width, height, screen) || !unobstructed(camera, anchor, robot))
      {
        continue;
      }

      world_marker marker;
      marker.position = anchor;
      marker.expires = now + marker_lifetime;
      marker.name = robot_name(previous);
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

std::span<const mvm_hud::observed_spawn> mvm_hud::spawn_observations(const wave_snapshot& wave)
{
  if (!wave.has_composition || wave.between_waves ||
      !matches_wave(wave) || wave.remaining > tracker.remaining)
  {
    return {};
  }

  const auto* connection = local_connection();
  if (!connection || connection != tracker.connection ||
      connection->GetTimeConnected() < tracker.connection_age)
  {
    return {};
  }

  return tracker.observations;
}

std::span<const mvm_hud::spawn_journal_entry> mvm_hud::spawn_journal()
{
  return {tracker.journal.data(), tracker.journal_size};
}

mvm_hud::compass_target mvm_hud::spawn_compass()
{
  return tracker.compass;
}

void mvm_hud::paint_spawn_markers(const wave_snapshot& wave, bool enabled, clock_type::time_point now)
{
  const auto connection = wave.has_composition && wave.current > 0 ? local_connection() : nullptr;
  if (!connection)
  {
    if (tracker.connection)
    {
      tracker = {};
    }
    return;
  }

  const float connection_age = connection->GetTimeConnected();
  if (tracker.connection != connection || connection_age < tracker.connection_age ||
      tracker.map_id != wave.map_id || tracker.mission_id != wave.mission_id)
  {
    tracker = {};
    tracker.connection = connection;
    tracker.map_id = wave.map_id;
    tracker.mission_id = wave.mission_id;
  }
  tracker.connection_age = connection_age;

  const bool same_wave = matches_wave(wave);
  const bool remaining_refilled = same_wave && wave.remaining > tracker.remaining;
  if (!same_wave || (wave.between_waves && !tracker.between_waves) || remaining_refilled)
  {
    tracker.observations.clear();
    tracker.journal_size = 0;
    tracker.compass_robots.clear();
    tracker.compass = {};
    clear_markers();
    if (remaining_refilled && !wave.between_waves && !tracker.between_waves)
    {
      tracker.slots.clear();
      tracker.has_sampled = false;
    }
    else if (!tracker.between_waves)
    {
      for (auto& slot : tracker.slots)
      {
        slot.pending_spawn = false;
        slot.pending_observation = false;
      }
    }
    tracker.next_sample = now;
  }
  tracker.wave = wave.current;
  tracker.maximum = wave.maximum;
  tracker.initial_enemies = wave.initial_enemies;
  tracker.remaining = wave.remaining;
  tracker.between_waves = wave.between_waves;

  auto* engine = g_interfaces.m_engine;
  const bool needs_sample = now >= tracker.next_sample;
  if (needs_sample)
  {
    const int max_clients = engine->get_max_clients();
    if (max_clients <= 0 || max_clients > max_player_slots)
    {
      tracker = {};
      return;
    }

    tracker.slots.resize(static_cast<std::size_t>(max_clients) + 1);
    sample_spawns(now);
    prune_compass_robots();
    sample_compass_target();
    tracker.next_sample = now + sample_period;
  }

  const bool view_available = enabled && g_interfaces.m_client && g_cl.m_local;
  const bool draw_world = view_available && wave.has_activity && g_interfaces.m_engine_trace;
  if (!draw_world)
  {
    clear_markers();
  }
  tracker.compass.has_bearing = false;
  if (!view_available)
  {
    return;
  }

  std::erase_if(tracker.markers, [now](const world_marker& marker) { return marker.expires <= now; });
  if (tracker.compass.count == 0 && (!draw_world || (!needs_sample && tracker.markers.empty())))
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

  orient_compass(view.m_angles.m_y);
  if (draw_world)
  {
    if (needs_sample)
    {
      mark_spawns(view.m_origin, width, height, now);
    }
    for (const auto& marker : tracker.markers)
    {
      draw_marker(marker, view.m_origin, width, height, now);
    }
  }
}
