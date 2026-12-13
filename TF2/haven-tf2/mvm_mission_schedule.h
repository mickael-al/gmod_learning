#ifndef GMOD_LEARNING_MVM_MISSION_SCHEDULE_H
#define GMOD_LEARNING_MVM_MISSION_SCHEDULE_H

#include "mvm_wave_hud.h"

#include <string_view>

namespace mvm_hud
{
  class mission_schedule
  {
    std::vector<enemy_row> opening_counts_;
    int estimated_index_ = -1;

  public:
    std::string_view difficulty;
    std::string_view title;
    std::string_view current_group;
    std::string_view next_group;
    int next_wave = 0;
    std::vector<std::string> next_robots;

    void update(const wave_snapshot& wave, bool same_wave);
  };
}

#endif // !GMOD_LEARNING_MVM_MISSION_SCHEDULE_H
