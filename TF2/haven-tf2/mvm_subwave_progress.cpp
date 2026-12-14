#include "pch.h"
#include "mvm_subwave_progress.h"

#include <algorithm>
#include <cstdint>
#include <iterator>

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

namespace
{
  using namespace mvm_hud;

  bool usable_hud_counts(const wave_snapshot& wave)
  {
    if (!wave.has_composition || wave.initial_enemies <= 0 ||
        wave.remaining < 0 || wave.remaining > wave.initial_enemies)
    {
      return false;
    }

    std::int64_t sum = 0;
    for (const auto& enemy : wave.enemies)
    {
      if (enemy.icon.empty() || enemy.remaining < 0)
      {
        return false;
      }
      sum += enemy.remaining;
    }
    return sum == wave.remaining;
  }

  std::optional<std::int64_t> possible_deaths(const planned_lot& lot,
                                               std::span<const enemy_row> opening,
                                               std::span<const enemy_row> remaining)
  {
    if (lot.support || lot.total <= 0 || lot.counts.empty() || opening.empty())
    {
      return std::nullopt;
    }

    std::int64_t planned = 0;
    std::int64_t deaths = 0;
    for (const auto& type : lot.counts)
    {
      const auto initial = count_remaining(opening, type.icon);
      const auto current = count_remaining(remaining, type.icon);
      if (type.count < 0 || initial < type.count || current > initial)
      {
        return std::nullopt;
      }
      planned += type.count;
      deaths += (std::min)(initial - current, static_cast<std::int64_t>(type.count));
    }
    return planned == lot.total ? std::optional{deaths} : std::nullopt;
  }

  constexpr float sample_slack = 0.25f;

  bool could_have_started(const planned_lot& lot, std::span<const planned_lot> lots,
                          std::span<const std::optional<std::int64_t>> death_bounds,
                          std::optional<float> elapsed)
  {
    if (elapsed && lot.delay > *elapsed + sample_slack)
    {
      return false;
    }

    for (const auto& gate : lot.dependencies)
    {
      for (std::size_t index = 0; index < lots.size(); ++index)
      {
        const auto& predecessor = lots[index];
        if (predecessor.support || predecessor.group != gate.group || predecessor.total <= 0)
        {
          continue;
        }

        if (gate.wait_for_death)
        {
          if (death_bounds[index] && *death_bounds[index] < predecessor.total)
          {
            return false;
          }
        }
        if (elapsed && predecessor.delay >= 0.f)
        {
          const auto intervals = predecessor.batch > 0 ? (predecessor.total - 1) / predecessor.batch : 0;
          const auto earliest = predecessor.delay + intervals * (std::max)(predecessor.interval, 0.f) +
                                (std::max)(lot.delay, 0.f);
          if (earliest > *elapsed + sample_slack)
          {
            return false;
          }
        }
      }
    }
    return true;
  }

  bool all_exact_types_gone(const planned_lot& lot, std::span<const enemy_row> remaining)
  {
    return std::ranges::all_of(lot.counts, [remaining](const auto& type)
    {
      return type.count == 0 || count_remaining(remaining, type.icon) == 0;
    });
  }
}

void mvm_hud::lot_progress::attribute(std::span<const planned_lot> lots, const wave_snapshot& wave,
                                      std::string_view icon, std::int64_t count, bool defeated,
                                      std::span<const std::optional<std::int64_t>> death_bounds,
                                      std::optional<float> elapsed)
{
  struct candidate
  {
    std::size_t lot;
    std::size_t icon;
    std::int64_t available;
  };

  std::vector<candidate> candidates;
  std::int64_t total_capacity = 0;
  bool known_support_icon = false;
  for (std::size_t index = 0; index < lots.size(); ++index)
  {
    const auto& lot = lots[index];
    const auto type = std::ranges::find(lot.counts, icon, &progress_count::icon);
    if (type == lot.counts.end() && !lot.counts.empty())
    {
      continue;
    }

    known_support_icon |= lot.support && type != lot.counts.end();
    if ((defeated && lot.support) || !could_have_started(lot, lots, death_bounds, elapsed))
    {
      continue;
    }

    const auto type_index = type == lot.counts.end() ? lot.counts.size()
        : static_cast<std::size_t>(type - lot.counts.begin());
    std::int64_t capacity = count;
    if (type != lot.counts.end() && type->count >= 0)
    {
      const auto& evidence = tracked_[index].icons[type_index];
      const auto consumed = defeated ? evidence.defeated : evidence.spawned;
      capacity = (std::min)(count, type->count - consumed);
    }
    if (lot.total > 0)
    {
      std::int64_t consumed = 0;
      for (const auto& evidence : tracked_[index].icons)
      {
        consumed += defeated ? evidence.defeated : evidence.spawned;
      }
      capacity = (std::min)(capacity, lot.total - consumed);
    }

    if (capacity > 0)
    {
      total_capacity += capacity;
      candidates.push_back({index, type_index, capacity});
    }
  }

  if ((!defeated && !known_support_icon && std::ranges::find(wave.support_icons, icon) != wave.support_icons.end()) ||
      total_capacity < count)
  {
    return;
  }

  for (const auto& choice : candidates)
  {
    // Attribue seulement la quantite qui depasse la capacite des autres lots.
    const auto forced = count - (total_capacity - choice.available);
    auto& tracked = tracked_[choice.lot];
    if (forced <= 0 || choice.icon >= tracked.icons.size())
    {
      continue;
    }

    tracked.observed = true;
    auto& evidence = tracked.icons[choice.icon];
    if (defeated)
    {
      evidence.defeated += forced;
    }
    else
    {
      evidence.spawned += forced;
      if (have_previous_counts_ || !opening_counts_.empty())
      {
        evidence.alive_minimum += forced;
      }
    }
  }
}

mvm_hud::lot_estimate mvm_hud::lot_progress::update(
    std::span<const planned_lot> lots, const wave_snapshot& wave, bool same_wave,
    std::span<const progress_count> observed_spawns, time_point now)
{
  if (!same_wave || wave.between_waves || tracked_.size() != lots.size())
  {
    *this = {};
    for (const auto& lot : lots)
    {
      tracked_.push_back({std::vector<icon_evidence>(lot.counts.size())});
    }
  }

  const bool valid_counts = usable_hud_counts(wave);
  const bool counts_reshuffled = valid_counts && have_previous_counts_ &&
      std::ranges::any_of(wave.enemies, [&](const auto& enemy)
      {
        return count_remaining(wave.enemies, enemy.icon) > count_remaining(previous_counts_, enemy.icon);
      });
  if (counts_reshuffled)
  {
    // Un compteur en hausse signale une repartition changeante, pas des morts.
    opening_counts_.clear();
    for (auto& lot : tracked_)
    {
      for (auto& type : lot.icons)
      {
        type.alive_minimum = 0;
      }
    }
    have_previous_counts_ = false;
  }
  if (valid_counts && opening_counts_.empty() && wave.remaining == wave.initial_enemies)
  {
    opening_counts_ = wave.enemies;
  }
  if (wave.between_waves)
  {
    latest_setup_ = now;
    if (valid_counts)
    {
      previous_counts_ = wave.enemies;
      have_previous_counts_ = true;
    }
    return {};
  }

  if (!earliest_start_)
  {
    earliest_start_ = latest_setup_;
  }
  const auto elapsed = earliest_start_
      ? std::optional{std::chrono::duration<float>(now - *earliest_start_).count()}
      : std::nullopt;
  std::vector<std::optional<std::int64_t>> death_bounds(lots.size());
  if (valid_counts)
  {
    for (std::size_t index = 0; index < lots.size(); ++index)
    {
      death_bounds[index] = possible_deaths(lots[index], opening_counts_, wave.enemies);
    }
  }

  for (const auto& spawn : observed_spawns)
  {
    if (spawn.icon.empty() || spawn.count <= 0)
    {
      continue;
    }

    const auto old = std::ranges::find(previous_spawns_, spawn.icon, &observed_spawn::icon);
    const int previous = old == previous_spawns_.end() ? 0 : old->count;
    if (spawn.count > previous)
    {
      attribute(lots, wave, spawn.icon, spawn.count - previous, false, death_bounds, elapsed);
      if (old == previous_spawns_.end())
      {
        previous_spawns_.push_back({std::string(spawn.icon), spawn.count});
      }
      else
      {
        old->count = spawn.count;
      }
    }
  }

  if (valid_counts && have_previous_counts_)
  {
    std::vector<std::string_view> checked;
    for (const auto& enemy : previous_counts_)
    {
      if (std::ranges::find(checked, enemy.icon) != checked.end())
      {
        continue;
      }

      checked.push_back(enemy.icon);
      const auto defeated = count_remaining(previous_counts_, enemy.icon) - count_remaining(wave.enemies, enemy.icon);
      if (defeated <= 0)
      {
        continue;
      }

      attribute(lots, wave, enemy.icon, defeated, true, death_bounds, elapsed);
      for (std::size_t index = 0; index < lots.size(); ++index)
      {
        const auto types = std::span(lots[index].counts);
        const auto type = std::ranges::find(types, enemy.icon, &progress_count::icon);
        if (!lots[index].support && type != types.end())
        {
          auto& alive = tracked_[index].icons[type - types.begin()].alive_minimum;
          alive = (std::max)(std::int64_t{0}, alive - defeated);
        }
      }
    }
  }
  if (valid_counts)
  {
    previous_counts_ = wave.enemies;
    have_previous_counts_ = true;
  }

  struct group_state
  {
    int number;
    bool started = false;
    bool completed = true;
    bool active = false;
  };

  std::vector<group_state> groups;
  lot_estimate estimate;
  for (std::size_t index = 0; index < lots.size(); ++index)
  {
    const auto& lot = lots[index];
    if (lot.support || lot.group < 0)
    {
      continue;
    }

    auto group = std::ranges::find(groups, lot.group, &group_state::number);
    if (group == groups.end())
    {
      groups.push_back({lot.group});
      group = std::prev(groups.end());
    }

    const auto& tracked = tracked_[index];
    std::int64_t confirmed_deaths = 0;
    std::int64_t alive_minimum = 0;
    for (const auto& type : tracked.icons)
    {
      confirmed_deaths += type.defeated;
      alive_minimum += type.alive_minimum;
    }

    const bool opening = earliest_start_ && lot.group == 0 && lot.delay == 0.f &&
                         lot.dependencies.empty() && !lot.unknown_dependency;
    const bool completed = lot.total > 0 && (confirmed_deaths >= lot.total ||
        (death_bounds[index] && all_exact_types_gone(lot, wave.enemies)));
    const bool active = !completed && valid_counts && ((tracked.observed && alive_minimum > 0) ||
        ((tracked.observed || opening) && death_bounds[index] && *death_bounds[index] < lot.total));
    group->started |= tracked.observed || opening || completed;
    group->completed &= completed;
    group->active |= active;
    if (active && tracked.observed)
    {
      estimate.observed_group = (std::max)(estimate.observed_group, lot.group);
    }
  }

  for (const auto& group : groups)
  {
    if (group.started)
    {
      estimate.started_groups.push_back(group.number);
    }
    if (group.completed)
    {
      estimate.completed_groups.push_back(group.number);
    }
    if (group.active)
    {
      estimate.active_groups.push_back(group.number);
    }
  }
  return estimate;
}
