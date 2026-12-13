#ifndef GMOD_LEARNING_MVM_WAVE_HUD_H
#define GMOD_LEARNING_MVM_WAVE_HUD_H

#include <cstdint>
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
    std::vector<enemy_row> enemies;
    std::vector<std::string> support;
    std::vector<std::string> active_icons;
  };

  wave_snapshot read();
}

#endif // !GMOD_LEARNING_MVM_WAVE_HUD_H
