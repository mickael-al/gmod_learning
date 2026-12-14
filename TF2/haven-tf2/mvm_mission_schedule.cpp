#include "pch.h"
#include "mvm_mission_schedule.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <span>

namespace mvm_hud
{
  struct wiki_detail
  {
    std::string_view name, text;
  };

  struct wiki_icon
  {
    std::string_view key, label;
    bool giant, crit;
  };

  struct wiki_unit
  {
    std::string_view name, skill;
    std::span<const wiki_icon> icons;
    std::span<const std::string_view> notes;
  };

  struct wiki_pack
  {
    // Ces colonnes appartiennent a la formation, meme si elle comporte plusieurs classes.
    std::string_view batch, max_active, total, start_delay, interval, credits;
    std::span<const wiki_unit> units;
    std::span<const std::string_view> notes;
  };

  struct wiki_group
  {
    std::string_view id;
    bool support;
    std::span<const wiki_pack> packs;
    std::span<const std::string_view> notes;
  };

  struct wiki_wave
  {
    std::string_view label;
    std::span<const wiki_group> groups;
  };

  struct wiki_mission
  {
    std::string_view map_id, key, title, difficulty, source;
    std::span<const wiki_detail> details, notes;
    std::span<const wiki_wave> waves;
  };
}

namespace
{
  using namespace mvm_hud;

#include "mvm_mission_schedule_data.inc"

  constexpr bool catalog_has_main_groups()
  {
    for (const auto& map : mission_maps)
    {
      for (const auto& mission : map)
      {
        if (mission.waves.empty())
        {
          return false;
        }
        for (const auto& wave : mission.waves)
        {
          bool has_main_group = false;
          for (const auto& group : wave.groups)
          {
            if (group.id.empty() || group.packs.empty())
            {
              return false;
            }
            has_main_group = has_main_group || !group.support;
          }
          if (!has_main_group)
          {
            return false;
          }
        }
      }
    }
    return true;
  }

  static_assert(catalog_has_main_groups(), "Chaque vague MvM doit contenir un groupe principal nomme.");

  const wiki_mission* find_mission(const wave_snapshot& wave)
  {
    for (const auto& map : mission_maps)
    {
      const auto plan = std::ranges::find_if(map, [&wave](const wiki_mission& mission)
      {
        return mission.map_id == wave.map_id && mission.key == wave.mission_id;
      });
      if (plan != map.end())
      {
        return &*plan;
      }
    }
    return nullptr;
  }

  std::string_view difficulty_label(std::string_view name)
  {
    if (name == "Intermediate")
    {
      return "Intermediaire";
    }
    if (name == "Advanced")
    {
      return "Avance";
    }
    if (name == "Nightmare")
    {
      return "Cauchemar";
    }
    return name;
  }

  int number(std::string_view value)
  {
    int result = -1;
    if (value.empty())
    {
      return result;
    }

    // Le wiki utilise la virgule comme separateur de milliers.
    std::string digits(value);
    std::erase(digits, ',');
    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == digits.data() + digits.size() && result >= 0
               ? result : -1;
  }

  float seconds(std::string_view value)
  {
    if (value.empty())
    {
      return -1.f;
    }

    float result = -1.f;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() &&
           std::isfinite(result) && result >= 0.f ? result : -1.f;
  }

  int robots_per_icon(const wiki_pack& pack)
  {
    const int total = number(pack.total);
    if (total < 0)
    {
      return -1;
    }

    int members = 0;
    for (const auto& unit : pack.units)
    {
      if (unit.icons.size() == 0)
      {
        return -1;
      }

      const auto key = unit.icons.begin()->key;
      if (!std::ranges::all_of(unit.icons, [key](const wiki_icon& icon) { return icon.key == key; }))
      {
        return -1;
      }

      if (pack.units.size() > 1 &&
          (unit.name.find('/') != std::string_view::npos ||
           std::ranges::any_of(unit.notes, [](std::string_view note)
           {
             return note.find("Random") != std::string_view::npos ||
                    note.find("random") != std::string_view::npos ||
                    note.find(" chance to ") != std::string_view::npos;
           })))
      {
        return -1;
      }
      members += static_cast<int>(unit.icons.size());
    }

    const int batch = number(pack.batch);
    return members > 0 && total % members == 0 && (batch < 0 || batch % members == 0)
               ? total / members : -1;
  }

  void add_pack_counts(std::vector<progress_count>& counts, const wiki_pack& pack)
  {
    const auto per_icon = robots_per_icon(pack);
    for (const auto& unit : pack.units)
    {
      for (const auto& icon : unit.icons)
      {
        const auto entry = std::ranges::find(counts, icon.key, &progress_count::icon);
        if (entry == counts.end())
        {
          counts.push_back({icon.key, per_icon});
        }
        else
        {
          entry->count = entry->count < 0 || per_icon < 0 ? -1 : entry->count + per_icon;
        }
      }
    }
  }

  progress_group build_group_counts(const wiki_group& group)
  {
    progress_group result;
    result.total = 0;
    for (const auto& pack : group.packs)
    {
      const auto total = number(pack.total);
      result.total = total < 0 || result.total < 0 ? -1 : result.total + total;
      add_pack_counts(result.counts, pack);
    }
    return result;
  }

  void add_lot_dependencies(planned_lot& lot, std::span<const std::string_view> notes,
                            std::span<const wiki_group* const> main_groups, bool applies_to_whole_lot = true)
  {
    struct condition
    {
      std::string_view suffix;
      bool wait_for_death;
    };
    constexpr std::string_view prefix = "Begins after ";
    constexpr std::string_view conjunction = " and ";
    constexpr condition conditions[] = {
      {" has finished spawning", false},
      {" have finished spawning", false},
      {" is all dead", true},
      {" are all dead", true}
    };
    for (auto note : notes)
    {
      if (!note.starts_with(prefix))
      {
        continue;
      }

      const auto rule = std::ranges::find_if(conditions, [note](const condition& candidate)
      {
        return note.ends_with(candidate.suffix);
      });
      if (!applies_to_whole_lot || rule == std::end(conditions))
      {
        lot.unknown_dependency = true;
        continue;
      }

      const bool wait_for_death = rule->wait_for_death;
      note.remove_prefix(prefix.size());
      note.remove_suffix(rule->suffix.size());
      for (;;)
      {
        const auto split = note.find(conjunction);
        auto reference = note.substr(0, split);
        if (reference.starts_with("wave "))
        {
          reference.remove_prefix(sizeof("wave ") - 1);
        }
        const auto group = std::ranges::find_if(main_groups, [reference](const auto* candidate)
        {
          return candidate->id == reference;
        });
        const auto index = static_cast<int>(group - main_groups.begin());
        if (group == main_groups.end() || index == lot.group)
        {
          lot.unknown_dependency = true;
        }
        else if (std::ranges::none_of(lot.dependencies, [index, wait_for_death](const lot_dependency& dep)
        {
          return dep.group == index && dep.wait_for_death == wait_for_death;
        }))
        {
          lot.dependencies.push_back({index, wait_for_death});
        }

        if (split == std::string_view::npos)
        {
          break;
        }
        note.remove_prefix(split + conjunction.size());
      }
    }
  }

  void build_planned_lots(std::vector<planned_lot>& lots, const wiki_wave& wave,
                         std::span<const wiki_group* const> main_groups)
  {
    lots.clear();
    for (const auto& group : wave.groups)
    {
      const auto group_entry = std::ranges::find(main_groups, &group);
      const auto index = group_entry == main_groups.end() ? -1 : static_cast<int>(group_entry - main_groups.begin());
      for (const auto& pack : group.packs)
      {
        auto& lot = lots.emplace_back();
        lot.group = index;
        lot.support = group.support;
        lot.total = number(pack.total);
        lot.batch = number(pack.batch);
        lot.delay = seconds(pack.start_delay);
        lot.interval = seconds(pack.interval);
        add_pack_counts(lot.counts, pack);
        add_lot_dependencies(lot, group.notes, main_groups);
        add_lot_dependencies(lot, pack.notes, main_groups);
        for (const auto& unit : pack.units)
        {
          add_lot_dependencies(lot, unit.notes, main_groups, pack.units.size() == 1);
        }
      }
    }
  }

  std::string robot_name(const wiki_unit& unit)
  {
    std::string label(unit.name);
    if (label.empty() && !unit.icons.empty())
    {
      label = unit.icons.front().label;
    }
    if (!unit.icons.empty() &&
        std::ranges::all_of(unit.icons, [](const wiki_icon& icon) { return icon.giant; }) &&
        !label.starts_with("Giant ") && !label.starts_with("Geant "))
    {
      label = "Geant " + label;
    }
    return label;
  }

  mission_unit_summary describe_unit(const wiki_unit& unit, std::string_view name)
  {
    mission_unit_summary summary;
    summary.name = name;
    if (unit.icons.size() == 1 && unit.icons.front().crit)
    {
      summary.name += " (crit.)";
    }
    if (unit.icons.size() > 1)
    {
      const auto key = unit.icons.front().key;
      if (std::ranges::all_of(unit.icons, [key](const wiki_icon& icon) { return icon.key == key; }))
      {
        summary.name += " x" + std::to_string(unit.icons.size()) + "/escouade";
        if (std::ranges::all_of(unit.icons, [](const wiki_icon& icon) { return icon.crit; }))
        {
          summary.name += " (crit.)";
        }
      }
      else
      {
        summary.name += " [";
        for (auto icon = unit.icons.begin(); icon != unit.icons.end(); ++icon)
        {
          if (icon != unit.icons.begin())
          {
            summary.name += " / ";
          }
          summary.name += icon->label;
          if (icon->giant)
          {
            summary.name += " (geant)";
          }
          if (icon->crit)
          {
            summary.name += " (crit.)";
          }
        }
        summary.name += ']';
      }
    }

    if (!unit.skill.empty() && unit.skill != "-")
    {
      const bool tank = !unit.icons.empty() && unit.icons.front().key == "tank";
      summary.difficulty = (tank ? "PV " : "") + std::string(unit.skill);
    }
    summary.notes.assign(unit.notes.begin(), unit.notes.end());
    return summary;
  }

  mission_group_summary describe_group(const wiki_group& group, std::string label)
  {
    struct robot_total
    {
      std::string name;
      int count;
    };

    mission_group_summary result;
    result.label = std::move(label);
    result.support = group.support;
    result.notes.assign(group.notes.begin(), group.notes.end());
    std::vector<robot_total> totals;

    for (const auto& pack : group.packs)
    {
      mission_lot_summary lot;
      lot.batch = pack.batch;
      lot.max_active = pack.max_active;
      lot.total = pack.total;
      lot.start_delay = pack.start_delay;
      lot.interval = pack.interval;
      lot.credits = pack.credits;
      lot.notes.assign(pack.notes.begin(), pack.notes.end());

      const int per_icon = robots_per_icon(pack);
      for (const auto& unit : pack.units)
      {
        auto name = robot_name(unit);
        lot.units.push_back(describe_unit(unit, name));

        const int count = per_icon < 0 ? -1 : per_icon * static_cast<int>(unit.icons.size());
        const auto existing = std::ranges::find(totals, name, &robot_total::name);
        if (existing == totals.end())
        {
          totals.push_back({std::move(name), count});
        }
        else
        {
          existing->count = existing->count < 0 || count < 0 ? -1 : existing->count + count;
        }
      }
      result.lots.push_back(std::move(lot));
    }

    for (auto& robot : totals)
    {
      if (robot.count > 0)
      {
        robot.name = std::to_string(robot.count) + " x " + robot.name;
      }
      result.robots.push_back(std::move(robot.name));
    }
    return result;
  }

  struct group_position
  {
    const wiki_group* group = nullptr;
    int wave = 0;
  };

  group_position following_group(const wiki_mission& mission, std::span<const wiki_group* const> groups,
                                 std::size_t index, int current_wave, const lot_estimate& lots)
  {
    for (auto next = index + 1; next < groups.size(); ++next)
    {
      const auto rank = static_cast<int>(next);
      if (std::ranges::find(lots.started_groups, rank) == lots.started_groups.end() &&
          std::ranges::find(lots.active_groups, rank) == lots.active_groups.end() &&
          std::ranges::find(lots.completed_groups, rank) == lots.completed_groups.end())
      {
        return {groups[next], current_wave};
      }
    }

    if (static_cast<std::size_t>(current_wave) < mission.waves.size())
    {
      const auto& following = mission.waves[current_wave];
      const auto first = std::ranges::find_if(following.groups, [](const wiki_group& group)
      {
        return !group.support;
      });
      if (first != following.groups.end())
      {
        return {&*first, current_wave + 1};
      }
    }
    return {};
  }

  std::string group_label(std::string_view role, group_position position, int current_wave)
  {
    std::string label(role);
    label += ' ';
    if (position.wave != current_wave)
    {
      label += "V" + std::to_string(position.wave) + " ";
    }
    label += position.group->id;
    return label;
  }

  void catalog_diagnostic(std::vector<std::string>& details, const wave_snapshot& wave,
                          std::string_view reason, std::size_t planned_waves, std::size_t groups)
  {
    details.clear();
    details.emplace_back(reason);
    details.push_back("Carte " + wave.map_id + " | Mission " + wave.mission_id);
    details.push_back("HUD vague " + std::to_string(wave.current) + "/" +
                      std::to_string(wave.maximum) + " | Catalogue " +
                      std::to_string(planned_waves) + " vagues");
    details.push_back("Groupes de la vague dans le catalogue " + std::to_string(groups));
  }

  const char* evidence_label(progress_evidence evidence)
  {
    switch (evidence)
    {
      case progress_evidence::opening:
        return "Position estimee d'apres le debut du planning";
      case progress_evidence::wave_percentage:
        return "Position estimee d'apres la barre et les effectifs du planning";
      case progress_evidence::activation:
        return "Position estimee d'apres les types signales par le HUD";
      case progress_evidence::remaining_delta:
        return "Position estimee d'apres les variations du HUD";
      case progress_evidence::wave_total:
        return "Position estimee d'apres le total de robots restants";
      case progress_evidence::class_capacity:
        return "Position estimee d'apres les effectifs par type";
      case progress_evidence::observed_spawns:
        return "Position estimee d'apres les apparitions relevees";
      default:
        return "Planning de la mission";
    }
  }
}

void mvm_hud::mission_schedule::update(const wave_snapshot& wave, bool same_wave,
                                       std::chrono::steady_clock::time_point now)
{
  difficulty = {};
  title = {};
  wave_label = {};
  catalog_error = {};
  current_group = {};
  observed_group = {};
  overlapping_groups.clear();
  next_group = {};
  next_wave = 0;
  opening_estimate = false;

  const auto* mission = find_mission(wave);
  if (!mission)
  {
    active_wave_ = nullptr;
    group_rows = {};
    wave_rows.clear();
    details.clear();
    return;
  }

  title = mission->title;
  difficulty = difficulty_label(mission->difficulty);
  const auto planned_count = mission->waves.size();
  const bool valid_wave_index = wave.current > 0 && static_cast<std::size_t>(wave.current) <= planned_count;
  if (!valid_wave_index ||
      (wave.maximum > 0 && static_cast<std::size_t>(wave.maximum) != planned_count))
  {
    active_wave_ = nullptr;
    group_rows = {};
    wave_rows.clear();
    catalog_error = "Numerotation differente du planning";
    const auto groups = valid_wave_index ? mission->waves[wave.current - 1].groups.size() : 0;
    catalog_diagnostic(details, wave, catalog_error, planned_count, groups);
    return;
  }

  const auto* planned_wave = &mission->waves[wave.current - 1];
  wave_label = planned_wave->label;
  const bool rebuild_groups = planned_wave != active_wave_ || main_groups_.empty();
  if (rebuild_groups)
  {
    active_wave_ = planned_wave;
    main_groups_.clear();
    group_counts_.clear();
    support_icons_.clear();
    wave_rows.clear();
    wave_rows.reserve(planned_wave->groups.size());

    for (const auto& group : planned_wave->groups)
    {
      wave_rows.push_back(describe_group(group, std::string(group.id)));
      auto counts = build_group_counts(group);
      if (group.support)
      {
        for (const auto& robot : counts.counts)
        {
          if (std::ranges::find(support_icons_, robot.icon) == support_icons_.end())
          {
            support_icons_.push_back(robot.icon);
          }
        }
      }
      else if (!group.id.empty() && !group.packs.empty())
      {
        main_groups_.push_back(&group);
        group_counts_.push_back(std::move(counts));
      }
    }
    build_planned_lots(planned_lots_, *planned_wave, main_groups_);
  }

  if (main_groups_.empty())
  {
    group_rows = {};
    wave_rows.clear();
    catalog_error = "Groupe principal absent du planning";
    catalog_diagnostic(details, wave, catalog_error, planned_count, planned_wave->groups.size());
    return;
  }

  std::vector<progress_count> spawns;
  for (const auto& observed : spawn_observations(wave))
  {
    spawns.push_back({observed.icon, observed.count});
  }

  const auto estimated = progress_.update(group_counts_, wave, same_wave && !rebuild_groups,
                                           spawns, support_icons_);
  const auto lots = lot_progress_.update(planned_lots_, wave, same_wave && !rebuild_groups, spawns, now);
  const auto valid_index = [this](int index)
  {
    return index >= 0 && static_cast<std::size_t>(index) < main_groups_.size();
  };
  auto selected_index = valid_index(lots.observed_group) ? lots.observed_group : estimated.index;
  if (std::ranges::find(lots.completed_groups, selected_index) != lots.completed_groups.end())
  {
    int newest_active = -1;
    for (const int active : lots.active_groups)
    {
      if (valid_index(active) && active > newest_active)
      {
        newest_active = active;
      }
    }
    if (newest_active >= 0)
    {
      selected_index = newest_active;
    }
  }
  const bool has_estimate = valid_index(selected_index);
  const bool selected_observed = has_estimate && selected_index == lots.observed_group;
  const auto current_index = has_estimate ? static_cast<std::size_t>(selected_index) : 0;
  const auto* selected = has_estimate ? main_groups_[current_index] : nullptr;
  const group_position first{main_groups_[current_index], wave.current};
  const auto second = following_group(*mission, main_groups_, current_index, wave.current, lots);
  const auto next = has_estimate ? second : first;

  const auto evidence = selected_observed ? progress_evidence::observed_spawns : estimated.evidence;
  opening_estimate = evidence == progress_evidence::opening;
  current_group = selected ? selected->id : std::string_view{};
  if (selected_observed)
  {
    observed_group = selected->id;
    for (const int active : lots.active_groups)
    {
      if (valid_index(active) && active < selected_index)
      {
        overlapping_groups.push_back(main_groups_[active]->id);
      }
    }
  }
  next_group = next.group ? next.group->id : std::string_view{};
  next_wave = next.wave;

  if (!rebuild_groups && selected == detail_current_ && second.group == detail_next_ &&
      evidence == detail_evidence_ && selected_observed == detail_observed_)
  {
    return;
  }
  detail_current_ = selected;
  detail_next_ = second.group;
  detail_evidence_ = evidence;
  detail_observed_ = selected_observed;

  for (std::size_t index = 0; index < wave_rows.size(); ++index)
  {
    const auto* group = &planned_wave->groups[index];
    wave_rows[index].current = group == selected;
    wave_rows[index].upcoming = group == next.group;
  }

  const char* first_role = selected_observed ? "Observee" :
                           has_estimate ? (opening_estimate ? "Debut estime" : "Estimee") : "Depart";
  group_rows[0] = describe_group(*first.group, group_label(first_role, first, wave.current));
  group_rows[0].current = has_estimate;
  group_rows[0].upcoming = !has_estimate;
  if (second.group)
  {
    group_rows[1] = describe_group(*second.group, group_label(has_estimate ? "Suivante" : "Ensuite",
                                                            second, wave.current));
    group_rows[1].upcoming = has_estimate;
  }
  else
  {
    group_rows[1] = {};
    group_rows[1].label = "Suite";
    group_rows[1].robots = {"Fin du planning"};
  }

  details = {selected_observed ? "Position d'apres les apparitions ou eliminations par lot" :
                                 evidence_label(evidence)};
}
