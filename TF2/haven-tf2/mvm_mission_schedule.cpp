#include "pch.h"
#include "mvm_mission_schedule.h"

#include <algorithm>
#include <initializer_list>
#include <span>

namespace
{
  struct planned_robot
  {
    std::string_view icon;
    int count;
    bool upper_spawn = false;
  };

  struct planned_group
  {
    int wave;
    std::string_view id;
    std::initializer_list<planned_robot> robots;
  };

  struct mission_plan
  {
    std::string_view map_id;
    std::string_view mission_id;
    std::string_view title;
    std::string_view difficulty;
    int wave_count;
    std::span<const planned_group> groups;
  };

#include "mvm_mission_schedule_data.inc"

  const mission_plan* find_mission(const mvm_hud::wave_snapshot& wave)
  {
    const auto plan = std::ranges::find_if(missions, [&wave](const mission_plan& candidate)
    {
      return candidate.map_id == wave.map_id && candidate.mission_id == wave.mission_id &&
             candidate.wave_count == wave.maximum;
    });
    return plan == std::end(missions) ? nullptr : plan;
  }

  std::span<const planned_group> groups_for_wave(const mission_plan& plan, int wave)
  {
    const auto first = std::ranges::lower_bound(plan.groups, wave, {}, &planned_group::wave);
    const auto last = std::ranges::upper_bound(first, plan.groups.end(), wave, {}, &planned_group::wave);
    return {first, last};
  }

  std::int64_t remaining_count(std::span<const mvm_hud::enemy_row> rows, std::string_view icon)
  {
    std::int64_t count = 0;
    for (const auto& enemy : rows)
    {
      if (enemy.icon == icon)
      {
        count += enemy.remaining;
      }
    }
    return count;
  }

  int estimate_from_appearance(std::span<const planned_group> groups, std::string_view icon)
  {
    const auto first = std::ranges::find_if(groups, [icon](const planned_group& group)
    {
      return std::ranges::any_of(group.robots, [icon](const planned_robot& robot)
      {
        return robot.icon == icon;
      });
    });
    return first == groups.end() ? -1 : static_cast<int>(first - groups.begin());
  }

  int estimate_from_defeats(std::span<const planned_group> groups, std::string_view icon,
                            std::int64_t initial, std::int64_t defeated)
  {
    if (defeated <= 0)
    {
      return -1;
    }

    int estimate = -1;
    std::int64_t total = 0;
    for (std::size_t index = 0; index < groups.size(); ++index)
    {
      for (const auto& robot : groups[index].robots)
      {
        if (robot.icon != icon)
        {
          continue;
        }
        if (robot.count <= 0)
        {
          return -1;
        }

        total += robot.count;
        if (estimate < 0 && total >= defeated)
        {
          estimate = static_cast<int>(index);
        }
      }
    }

    // Des pertes au-dela du cumul force un groupe plus loin dans le planning.
    // On utilise ce signal seulement si les effectifs du wiki et du HUD coincident.
    return total == initial ? estimate : -1;
  }
}

void mvm_hud::mission_schedule::update(const wave_snapshot& wave, bool same_wave)
{
  difficulty = {};
  title = {};
  current_group = {};
  next_group = {};
  next_wave = 0;
  next_robots.clear();

  if (!same_wave || wave.between_waves)
  {
    estimated_index_ = -1;
    opening_counts_.clear();
  }

  const auto* plan = find_mission(wave);
  if (!plan || wave.current <= 0)
  {
    return;
  }
  const auto groups = groups_for_wave(*plan, wave.current);
  if (groups.empty())
  {
    return;
  }

  difficulty = plan->difficulty;
  title = plan->title;
  if (wave.has_composition && wave.initial_enemies > 0 && opening_counts_.empty() &&
      wave.remaining == wave.initial_enemies)
  {
    opening_counts_ = wave.enemies;
  }

  const planned_group* upcoming = nullptr;
  if (wave.between_waves)
  {
    upcoming = &groups.front();
  }
  else
  {
    if (groups.size() == 1)
    {
      estimated_index_ = 0;
    }

    for (const auto& icon : wave.active_icons)
    {
      if (std::ranges::find(wave.support_icons, icon) == wave.support_icons.end())
      {
        estimated_index_ = (std::max)(estimated_index_, estimate_from_appearance(groups, icon));
      }
    }
    if (wave.has_composition)
    {
      for (const auto& enemy : opening_counts_)
      {
        const auto initial = remaining_count(opening_counts_, enemy.icon);
        const auto defeated = initial - remaining_count(wave.enemies, enemy.icon);
        estimated_index_ = (std::max)(estimated_index_,
                                      estimate_from_defeats(groups, enemy.icon, initial, defeated));
      }
    }

    if (estimated_index_ >= 0 && static_cast<std::size_t>(estimated_index_) < groups.size())
    {
      const auto index = static_cast<std::size_t>(estimated_index_);
      current_group = groups[index].id;
      if (index + 1 < groups.size())
      {
        upcoming = &groups[index + 1];
      }
      else
      {
        const auto following_wave = groups_for_wave(*plan, wave.current + 1);
        if (!following_wave.empty())
        {
          upcoming = &following_wave.front();
        }
      }
    }
  }

  if (upcoming)
  {
    next_group = upcoming->id;
    next_wave = upcoming->wave;
    for (const auto& robot : upcoming->robots)
    {
      std::string label(robot.icon);
      std::ranges::replace(label, '_', ' ');
      if (robot.count > 0)
      {
        label = std::to_string(robot.count) + " x " + label;
      }
      if (robot.upper_spawn)
      {
        label += " (haut)";
      }
      next_robots.push_back(std::move(label));
    }
  }
}
