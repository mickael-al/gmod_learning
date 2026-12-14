#ifndef GMOD_LEARNING_MVM_SUBWAVE_PROGRESS_H
#define GMOD_LEARNING_MVM_SUBWAVE_PROGRESS_H

#include "mvm_wave_hud.h"

#include <optional>
#include <span>
#include <string_view>

namespace mvm_hud
{
  struct progress_count
  {
    std::string_view icon;
    int count;
  };

  struct progress_group
  {
    // -1 indique une quantite inconnue, par exemple un choix aleatoire.
    std::vector<progress_count> counts;
    int total = -1;
  };

  enum class progress_evidence
  {
    none,
    opening,
    wave_percentage,
    activation,
    remaining_delta,
    wave_total,
    class_capacity,
    observed_spawns
  };

  struct subwave_estimate
  {
    // Premier rang compatible avec l'observation. Plusieurs groupes peuvent se chevaucher.
    int index = -1;
    progress_evidence evidence = progress_evidence::none;
  };

  class subwave_progress
  {
    subwave_estimate estimate_;
    bool saw_setup_ = false;
    std::vector<enemy_row> opening_counts_;
    std::vector<enemy_row> previous_counts_;

  public:
    // Les apparitions observees sont cumulatives pour cette tentative de vague.
    subwave_estimate update(std::span<const progress_group> groups, const wave_snapshot& wave,
                            bool same_wave, std::span<const progress_count> observed_spawns = {},
                            std::span<const std::string_view> planned_support_icons = {});
  };

  struct lot_dependency
  {
    int group;
    bool wait_for_death;
  };

  struct planned_lot
  {
    int group = -1;
    bool support = false;
    int total = -1;
    int batch = -1;
    float delay = -1.f;
    float interval = -1.f;
    std::vector<progress_count> counts;
    std::vector<lot_dependency> dependencies;
    bool unknown_dependency = false;
  };

  struct lot_estimate
  {
    int observed_group = -1;
    std::vector<int> active_groups;
    std::vector<int> completed_groups;
    std::vector<int> started_groups;
  };

  class lot_progress
  {
    using time_point = std::chrono::steady_clock::time_point;

    struct icon_evidence
    {
      std::int64_t spawned = 0;
      std::int64_t defeated = 0;
      std::int64_t alive_minimum = 0;
    };

    struct tracked_lot
    {
      std::vector<icon_evidence> icons;
      bool observed = false;
    };

    std::vector<tracked_lot> tracked_;
    std::vector<observed_spawn> previous_spawns_;
    std::vector<enemy_row> previous_counts_;
    std::vector<enemy_row> opening_counts_;
    std::optional<time_point> latest_setup_;
    std::optional<time_point> earliest_start_;
    bool have_previous_counts_ = false;

    void attribute(std::span<const planned_lot> lots, const wave_snapshot& wave,
                   std::string_view icon, std::int64_t count, bool defeated,
                   std::span<const std::optional<std::int64_t>> death_bounds,
                   std::optional<float> elapsed);

  public:
    lot_estimate update(std::span<const planned_lot> lots, const wave_snapshot& wave, bool same_wave,
                        std::span<const progress_count> observed_spawns, time_point now);
  };
}

#endif // !GMOD_LEARNING_MVM_SUBWAVE_PROGRESS_H
