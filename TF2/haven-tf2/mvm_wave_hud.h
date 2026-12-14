#ifndef GMOD_LEARNING_MVM_WAVE_HUD_H
#define GMOD_LEARNING_MVM_WAVE_HUD_H

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mvm_hud
{
  struct enemy_row
  {
    std::string icon;
    int remaining;
    bool giant;
  };

  struct wave_snapshot
  {
    int current = 0;
    int maximum = 0;
    int initial_enemies = 0;
    std::int64_t remaining = 0;
    bool has_composition = false;
    bool has_activity = false;
    bool between_waves = false;
    std::string map_id;
    std::string mission_id;
    std::vector<enemy_row> enemies;
    std::vector<std::string> support;
    std::vector<std::string> support_icons;
    std::vector<std::string> active_icons;
  };

  struct robot_spawn_sample
  {
    int counter = -1;
    int player_class = 0;
    bool alive_invader = false;
    bool giant = false;
    std::string icon;
  };

  struct observed_spawn
  {
    std::string icon;
    int count;
  };

  struct spawn_journal_entry
  {
    std::chrono::steady_clock::time_point observed_at;
    std::array<char, 32> name;
    float x, y, z;
    bool giant;
  };

  struct compass_target
  {
    std::array<char, 32> name{};
    int health = 0;
    std::size_t count = 0;
    float bearing = 0.f;
    bool has_bearing = false;
    bool unavailable = false;
  };

  wave_snapshot read();
  // La confirmation vient du relevé de joueur quand le drapeau réseau est indisponible.
  bool read_robot_spawn(int slot, robot_spawn_sample& sample, bool confirmed_fake_player = false);
  // Vue valide jusqu'au prochain appel a paint_spawn_markers.
  std::span<const observed_spawn> spawn_observations(const wave_snapshot& wave);
  // Ordre chronologique. Vue valide jusqu'au prochain appel a paint_spawn_markers.
  std::span<const spawn_journal_entry> spawn_journal();
  // Angle horizontal signe en radians par rapport a la vue. Positif a droite.
  compass_target spawn_compass();
  void paint_spawn_markers(const wave_snapshot& wave, bool enabled,
                           std::chrono::steady_clock::time_point now);
}

#endif // !GMOD_LEARNING_MVM_WAVE_HUD_H
