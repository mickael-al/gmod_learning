#ifndef GMOD_LEARNING_MVM_SUBWAVE_PROGRESS_H
#define GMOD_LEARNING_MVM_SUBWAVE_PROGRESS_H

#include "mvm_wave_hud.h"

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
}

#endif // !GMOD_LEARNING_MVM_SUBWAVE_PROGRESS_H
