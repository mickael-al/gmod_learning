#ifndef GMOD_LEARNING_MVM_MISSION_SCHEDULE_H
#define GMOD_LEARNING_MVM_MISSION_SCHEDULE_H

#include "mvm_subwave_progress.h"

#include <array>
#include <chrono>
#include <string_view>

namespace mvm_hud
{
  struct wiki_group;
  struct wiki_wave;

  struct mission_unit_summary
  {
    std::string name;
    std::string difficulty;
    std::vector<std::string_view> notes;

    bool operator==(const mission_unit_summary&) const = default;
  };

  struct mission_lot_summary
  {
    std::vector<mission_unit_summary> units;
    std::string_view batch, max_active, total, start_delay, interval, credits;
    std::vector<std::string_view> notes;

    bool operator==(const mission_lot_summary&) const = default;
  };

  struct mission_group_summary
  {
    std::string label;
    std::vector<std::string> robots;
    std::vector<mission_lot_summary> lots;
    std::vector<std::string_view> notes;
    bool current = false;
    bool upcoming = false;
    bool support = false;

    bool operator==(const mission_group_summary&) const = default;
  };

  class mission_schedule
  {
    subwave_progress progress_;
    lot_progress lot_progress_;
    const wiki_wave* active_wave_ = nullptr;
    std::vector<const wiki_group*> main_groups_;
    std::vector<progress_group> group_counts_;
    std::vector<std::string_view> support_icons_;
    std::vector<planned_lot> planned_lots_;
    const wiki_group* detail_current_ = nullptr;
    const wiki_group* detail_next_ = nullptr;
    progress_evidence detail_evidence_ = progress_evidence::none;
    bool detail_observed_ = false;

  public:
    std::string_view difficulty;
    std::string_view title;
    std::string_view wave_label;
    std::string_view catalog_error;
    std::string_view current_group;
    std::string_view observed_group;
    std::vector<std::string_view> overlapping_groups;
    std::string_view next_group;
    int next_wave = 0;
    bool opening_estimate = false;
    std::array<mission_group_summary, 2> group_rows;
    std::vector<mission_group_summary> wave_rows;
    std::vector<std::string> details;

    void update(const wave_snapshot& wave, bool same_wave,
                std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
  };
}

#endif // !GMOD_LEARNING_MVM_MISSION_SCHEDULE_H
