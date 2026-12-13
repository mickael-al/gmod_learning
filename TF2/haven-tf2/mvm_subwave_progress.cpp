#include "pch.h"
#include "mvm_subwave_progress.h"

#include <algorithm>
#include <cstdint>

namespace
{
  using namespace mvm_hud;

  std::int64_t count_remaining(std::span<const enemy_row> enemies, std::string_view icon)
  {
    std::int64_t count = 0;
    for (const auto& enemy : enemies)
    {
      if (enemy.icon == icon)
      {
        count += enemy.remaining;
      }
    }
    return count;
  }

  struct icon_capacity
  {
    std::int64_t count = 0;
    bool exact = true;
  };

  icon_capacity capacity_in_group(const progress_group& group, std::string_view icon)
  {
    icon_capacity result;
    for (const auto& unit : group.counts)
    {
      if (unit.icon != icon)
      {
        continue;
      }
      if (unit.count < 0)
      {
        result.exact = false;
      }
      else
      {
        result.count += unit.count;
      }
    }
    return result;
  }

  struct icon_progress
  {
    std::int64_t total = 0;
    int first_group = -1;
    int capacity_group = -1;
    bool exact = true;
  };

  icon_progress find_icon_progress(std::span<const progress_group> groups, std::string_view icon,
                                   std::int64_t observed)
  {
    icon_progress result;
    std::int64_t possible = 0;
    for (std::size_t index = 0; index < groups.size(); ++index)
    {
      const auto& group = groups[index];
      const auto capacity = capacity_in_group(group, icon);
      if (capacity.count == 0 && capacity.exact)
      {
        continue;
      }
      const int rank = static_cast<int>(index);
      if (result.first_group < 0)
      {
        result.first_group = rank;
      }

      result.total += capacity.count;
      result.exact = result.exact && capacity.exact;
      // Le total du groupe borne une variante dont la repartition exacte est inconnue.
      if (!capacity.exact && group.total < 0)
      {
        if (result.capacity_group < 0 && observed > possible)
        {
          result.capacity_group = rank;
        }
      }
      else
      {
        possible += capacity.exact ? capacity.count : (std::max)(capacity.count, std::int64_t(group.total));
        if (result.capacity_group < 0 && observed > 0 && observed <= possible)
        {
          result.capacity_group = rank;
        }
      }
    }
    return result;
  }

  bool is_support(const wave_snapshot& wave, std::span<const std::string_view> planned_support,
                  std::string_view icon)
  {
    return std::ranges::any_of(wave.support_icons, [icon](const auto& other) { return other == icon; }) ||
           std::ranges::find(planned_support, icon) != planned_support.end();
  }

  void advance(subwave_estimate& estimate, int candidate, progress_evidence evidence)
  {
    if (candidate >= 0 && (candidate > estimate.index ||
        (candidate == estimate.index && evidence > estimate.evidence)))
    {
      estimate = {candidate, evidence};
    }
  }

  subwave_estimate estimate_from_wave_progress(std::span<const progress_group> groups,
                                                const wave_snapshot& wave)
  {
    if (wave.initial_enemies <= 0 || wave.remaining < 0 || wave.remaining >= wave.initial_enemies)
    {
      return {};
    }

    std::int64_t planned_total = 0;
    for (const auto& group : groups)
    {
      if (group.total <= 0)
      {
        return {};
      }
      planned_total += group.total;
    }

    const std::int64_t defeated = std::int64_t(wave.initial_enemies) - wave.remaining;
    const bool matching_total = planned_total == wave.initial_enemies;
    // La barre compte les robots. Chaque groupe occupe une portion proportionnelle a son effectif.
    const auto position = matching_total ? static_cast<long double>(defeated) :
        (static_cast<long double>(defeated) * planned_total) / wave.initial_enemies;
    std::int64_t prefix = 0;
    for (std::size_t index = 0; index < groups.size(); ++index)
    {
      prefix += groups[index].total;
      if (position <= prefix)
      {
        return {static_cast<int>(index), matching_total ? progress_evidence::wave_total :
                                                          progress_evidence::wave_percentage};
      }
    }
    return {};
  }

  bool catalogue_matches_remaining(std::span<const progress_group> groups, const wave_snapshot& wave)
  {
    std::int64_t planned_total = 0;
    for (const auto& group : groups)
    {
      std::int64_t group_total = 0;
      for (const auto& unit : group.counts)
      {
        if (unit.count < 0)
        {
          return false;
        }
        group_total += unit.count;
      }
      if (group_total != group.total)
      {
        return false;
      }
      planned_total += group_total;
    }
    if (planned_total != wave.initial_enemies || planned_total <= wave.remaining)
    {
      return false;
    }

    std::int64_t classified_remaining = 0;
    for (const auto& enemy : wave.enemies)
    {
      classified_remaining += enemy.remaining;
    }
    if (classified_remaining != wave.remaining)
    {
      return false;
    }

    return std::ranges::all_of(wave.enemies, [&wave, groups](const auto& enemy)
    {
      const auto planned = find_icon_progress(groups, enemy.icon, 0).total;
      return planned >= count_remaining(wave.enemies, enemy.icon);
    });
  }

  void estimate_joined_wave(std::span<const progress_group> groups, const wave_snapshot& wave,
                            subwave_estimate& estimate)
  {
    std::vector<std::string_view> checked;
    for (const auto& group : groups)
    {
      for (const auto& unit : group.counts)
      {
        if (std::ranges::find(checked, unit.icon) != checked.end())
        {
          continue;
        }
        checked.push_back(unit.icon);
        const auto initial = find_icon_progress(groups, unit.icon, 0).total;
        const auto defeated = initial - count_remaining(wave.enemies, unit.icon);
        if (defeated > 0)
        {
          const auto progress = find_icon_progress(groups, unit.icon, defeated);
          advance(estimate, progress.capacity_group, progress_evidence::class_capacity);
        }
      }
    }
  }
}

mvm_hud::subwave_estimate mvm_hud::subwave_progress::update(
    std::span<const progress_group> groups, const wave_snapshot& wave, bool same_wave,
    std::span<const progress_count> observed_spawns, std::span<const std::string_view> planned_support_icons)
{
  if (!same_wave || wave.between_waves || groups.empty())
  {
    estimate_ = {};
    saw_setup_ = wave.between_waves;
    opening_counts_.clear();
    previous_counts_.clear();
  }
  if (groups.empty())
  {
    return estimate_;
  }

  const bool full_count = wave.has_composition && wave.initial_enemies > 0 &&
                          wave.remaining == wave.initial_enemies;
  if (full_count && opening_counts_.empty())
  {
    opening_counts_ = wave.enemies;
  }
  if (wave.between_waves)
  {
    return estimate_;
  }

  if (groups.size() == 1 || saw_setup_ || full_count)
  {
    advance(estimate_, 0, progress_evidence::opening);
  }

  if (wave.has_activity)
  {
    for (const auto& icon : wave.active_icons)
    {
      if (!is_support(wave, planned_support_icons, icon))
      {
        const auto candidate = find_icon_progress(groups, icon, 0).first_group;
        advance(estimate_, candidate, progress_evidence::activation);
      }
    }
  }

  subwave_estimate bar_estimate;
  if (wave.has_composition)
  {
    for (const auto& enemy : previous_counts_)
    {
      if (enemy.remaining > 0 && count_remaining(wave.enemies, enemy.icon) <
          count_remaining(previous_counts_, enemy.icon))
      {
        const auto candidate = find_icon_progress(groups, enemy.icon, 0).first_group;
        advance(estimate_, candidate, progress_evidence::remaining_delta);
      }
    }

    for (const auto& enemy : opening_counts_)
    {
      const auto initial = count_remaining(opening_counts_, enemy.icon);
      const auto defeated = initial - count_remaining(wave.enemies, enemy.icon);
      if (defeated <= 0)
      {
        continue;
      }

      const auto progress = find_icon_progress(groups, enemy.icon, defeated);
      advance(estimate_, progress.first_group, progress_evidence::remaining_delta);
      if (progress.exact && progress.total == initial)
      {
        advance(estimate_, progress.capacity_group, progress_evidence::class_capacity);
      }
    }

    bar_estimate = estimate_from_wave_progress(groups, wave);
    if (bar_estimate.evidence == progress_evidence::wave_total)
    {
      advance(estimate_, bar_estimate.index, bar_estimate.evidence);
    }
    if (opening_counts_.empty() && catalogue_matches_remaining(groups, wave))
    {
      estimate_joined_wave(groups, wave, estimate_);
    }
    previous_counts_ = wave.enemies;
  }

  for (const auto& spawn : observed_spawns)
  {
    if (spawn.count <= 0 || is_support(wave, planned_support_icons, spawn.icon))
    {
      continue;
    }

    const auto progress = find_icon_progress(groups, spawn.icon, spawn.count);
    advance(estimate_, progress.first_group, progress_evidence::observed_spawns);
    const auto initial = count_remaining(opening_counts_, spawn.icon);
    // Les apparitions et les pertes peuvent concerner les memes robots.
    if ((initial == 0 || spawn.count <= initial) && (!progress.exact || spawn.count <= progress.total))
    {
      advance(estimate_, progress.capacity_group, progress_evidence::observed_spawns);
    }
  }

  // Si les deux totaux different, cette position reste un repli
  // et laisse la priorite aux activations et pertes observees.
  if (bar_estimate.evidence == progress_evidence::wave_percentage &&
      estimate_.evidence <= progress_evidence::opening)
  {
    return bar_estimate;
  }

  return estimate_;
}
