#include "pch.h"
#include "mvm_mission_schedule.h"

#include <algorithm>
#include <charconv>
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

  progress_group build_group_counts(const wiki_group& group)
  {
    progress_group result;
    result.total = 0;
    for (const auto& pack : group.packs)
    {
      const auto total = number(pack.total);
      result.total = total < 0 || result.total < 0 ? -1 : result.total + total;
      const auto per_icon = robots_per_icon(pack);
      for (const auto& unit : pack.units)
      {
        for (const auto& icon : unit.icons)
        {
          const auto entry = std::ranges::find(result.counts, icon.key, &progress_count::icon);
          if (entry == result.counts.end())
          {
            result.counts.push_back({icon.key, per_icon});
          }
          else
          {
            entry->count = entry->count < 0 || per_icon < 0 ? -1 : entry->count + per_icon;
          }
        }
      }
    }
    return result;
  }

  std::string unit_label(const wiki_unit& unit)
  {
    std::string label(unit.name);
    if (label.empty() && unit.icons.size() > 0)
    {
      label = unit.icons.begin()->label;
    }
    if (unit.icons.size() > 0 &&
        std::ranges::all_of(unit.icons, [](const wiki_icon& icon) { return icon.giant; }) &&
        !label.starts_with("Giant ") && !label.starts_with("Geant "))
    {
      label = "Geant " + label;
    }
    if (!unit.skill.empty() && unit.skill != "-")
    {
      label += unit.icons.size() > 0 && unit.icons.begin()->key == "tank" ? " - PV " : " - ";
      label += unit.skill;
    }
    return label;
  }

  void append_overview(std::vector<std::string>& out, const wiki_group& group)
  {
    for (const auto& pack : group.packs)
    {
      const int per_icon = robots_per_icon(pack);
      for (const auto& unit : pack.units)
      {
        auto label = unit_label(unit);
        if (per_icon > 0)
        {
          label = std::to_string(per_icon * unit.icons.size()) + " x " + label;
        }
        out.push_back(std::move(label));
      }
    }
  }

  void append_stat(std::string& line, std::string_view label, std::string_view value)
  {
    if (value.empty() || value == "-")
    {
      return;
    }
    if (!line.empty())
    {
      line += " | ";
    }
    line += label;
    line += ' ';
    line += value;
  }

  void append_group(std::vector<std::string>& out, const wiki_group& group, std::string_view role)
  {
    std::string header(role);
    header += group.id;
    out.push_back(std::move(header));
    for (const auto note : group.notes)
    {
      out.emplace_back(note);
    }

    for (const auto& pack : group.packs)
    {
      for (const auto& unit : pack.units)
      {
        auto label = unit_label(unit);
        if (unit.icons.size() == 1 && unit.icons.begin()->crit)
        {
          label += " - Critiques";
        }
        if (unit.icons.size() > 1)
        {
          label += " [";
          for (auto icon = unit.icons.begin(); icon != unit.icons.end(); ++icon)
          {
            if (icon != unit.icons.begin())
            {
              label += " + ";
            }
            label += icon->label;
            if (icon->giant)
            {
              label += " (geant)";
            }
            if (icon->crit)
            {
              label += " (crit)";
            }
          }
          label += ']';
        }
        out.push_back(std::move(label));
        for (const auto note : unit.notes)
        {
          out.emplace_back(note);
        }
      }
      std::string counts;
      append_stat(counts, "Par lot", pack.batch);
      append_stat(counts, "Max actifs", pack.max_active);
      append_stat(counts, "Total", pack.total);
      append_stat(counts, "Credits", pack.credits);
      if (!counts.empty())
      {
        out.push_back(std::move(counts));
      }
      std::string delays;
      append_stat(delays, "Delai de depart (s)", pack.start_delay);
      append_stat(delays, "Intervalle (s)", pack.interval);
      if (!delays.empty())
      {
        out.push_back(std::move(delays));
      }
      for (const auto note : pack.notes)
      {
        out.emplace_back(note);
      }
    }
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

void mvm_hud::mission_schedule::update(const wave_snapshot& wave, bool same_wave)
{
  difficulty = {};
  title = {};
  wave_label = {};
  catalog_error = {};
  current_group = {};
  next_group = {};
  next_wave = 0;
  opening_estimate = false;

  const auto* mission = find_mission(wave);
  if (!mission)
  {
    active_wave_ = nullptr;
    next_robots.clear();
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
    next_robots.clear();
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

    for (const auto& group : planned_wave->groups)
    {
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
  }

  if (main_groups_.empty())
  {
    next_robots.clear();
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
  const wiki_group* selected = nullptr;
  const wiki_group* upcoming = nullptr;
  if (estimated.index >= 0 && static_cast<std::size_t>(estimated.index) < main_groups_.size())
  {
    const auto index = static_cast<std::size_t>(estimated.index);
    selected = main_groups_[index];
    if (index + 1 < main_groups_.size())
    {
      upcoming = main_groups_[index + 1];
      next_wave = wave.current;
    }
    else if (static_cast<std::size_t>(wave.current) < mission->waves.size())
    {
      const auto& following = mission->waves[wave.current];
      const auto first = std::ranges::find_if(following.groups, [](const wiki_group& group) { return !group.support; });
      if (first != following.groups.end())
      {
        upcoming = &*first;
        next_wave = wave.current + 1;
      }
    }
  }
  else
  {
    upcoming = main_groups_.front();
    next_wave = wave.current;
  }

  opening_estimate = estimated.evidence == progress_evidence::opening;
  current_group = selected ? selected->id : std::string_view{};
  next_group = upcoming ? upcoming->id : std::string_view{};

  if (!rebuild_groups && selected == detail_current_ && upcoming == detail_next_ &&
      estimated.evidence == detail_evidence_)
  {
    return;
  }
  detail_current_ = selected;
  detail_next_ = upcoming;
  detail_evidence_ = estimated.evidence;
  next_robots.clear();
  details.clear();

  details.emplace_back(wave_label);
  details.emplace_back(evidence_label(estimated.evidence));
  if (selected)
  {
    append_group(details, *selected, "Sous-vague estimee ");
  }
  if (upcoming)
  {
    append_overview(next_robots, *upcoming);
    append_group(details, *upcoming, "Sous-vague prevue ");
  }
  for (const auto& group : planned_wave->groups)
  {
    if (&group != selected && &group != upcoming)
    {
      append_group(details, group, group.support && group.id == "Support" ? "" : "Sous-vague ");
    }
  }
  details.emplace_back("Mission");
  for (const auto& field : mission->details)
  {
    details.push_back(std::string(field.name) + " - " + std::string(field.text));
  }
  for (const auto& note : mission->notes)
  {
    details.emplace_back(note.name);
    details.emplace_back(note.text);
  }
}
