#ifndef GMOD_LEARNING_MVM_MISSION_SCHEDULE_H
#define GMOD_LEARNING_MVM_MISSION_SCHEDULE_H

#include "mvm_subwave_progress.h"

#include <string_view>

namespace mvm_hud
{
  struct wiki_group;
  struct wiki_wave;

  class mission_schedule
  {
    subwave_progress progress_;
    const wiki_wave* active_wave_ = nullptr;
    std::vector<const wiki_group*> main_groups_;
    std::vector<progress_group> group_counts_;
    std::vector<std::string_view> support_icons_;
    const wiki_group* detail_current_ = nullptr;
    const wiki_group* detail_next_ = nullptr;
    progress_evidence detail_evidence_ = progress_evidence::none;

  public:
    std::string_view difficulty;
    std::string_view title;
    std::string_view wave_label;
    std::string_view catalog_error;
    std::string_view current_group;
    std::string_view next_group;
    int next_wave = 0;
    bool opening_estimate = false;
    std::vector<std::string> next_robots;
    std::vector<std::string> details;

    void update(const wave_snapshot& wave, bool same_wave);
  };
}

#endif // !GMOD_LEARNING_MVM_MISSION_SCHEDULE_H
