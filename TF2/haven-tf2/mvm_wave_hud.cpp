#include "pch.h"
#include "sdk.h"
#include "mvm_wave_hud.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string_view>
#include <utility>

namespace
{
  // Categories et tailles des tableaux du HUD dans tf_shareddefs.h et c_tf_objective_resource.h.
  constexpr int normal_flag = 1 << 0;
  constexpr int support_flag = 1 << 1;
  constexpr int mission_flag = 1 << 2;
  constexpr int giant_flag = 1 << 3;
  constexpr int slots_per_bank = 12;
  constexpr int icon_name_size = 64;

  struct bank_fields
  {
    const char* counts;
    const char* flags;
    const char* icons;
    const char* activity;
  };

  constexpr bank_fields first_bank = {
    "m_nMannVsMachineWaveClassCounts", "m_nMannVsMachineWaveClassFlags",
    "m_iszMannVsMachineWaveClassNames", "m_bMannVsMachineWaveClassActive"
  };
  constexpr bank_fields second_bank = {
    "m_nMannVsMachineWaveClassCounts2", "m_nMannVsMachineWaveClassFlags2",
    "m_iszMannVsMachineWaveClassNames2", "m_bMannVsMachineWaveClassActive2"
  };

  const recv_prop* find_property(const recv_table& table, const char* name)
  {
    if (!table.m_props)
    {
      return nullptr;
    }

    for (int i = 0; i < table.m_num_of_props; ++i)
    {
      const auto& property = table.m_props[i];
      if (property.m_var_name && std::strcmp(property.m_var_name, name) == 0)
      {
        return &property;
      }
    }

    return nullptr;
  }

  template <typename T>
  bool read_integer(const char* resource, const recv_prop* property, T& result)
  {
    if (!property || property->m_recv_type != dpt_int || property->m_offset < 0)
    {
      return false;
    }

    std::memcpy(&result, resource + property->m_offset, sizeof(result));
    return true;
  }

  bool read_flag(const char* resource, const recv_prop* property, bool& result)
  {
    // RecvPropBool utilise DPT_Int avec une valeur stockee sur un octet.
    std::uint8_t value = 0;
    if (!read_integer(resource, property, value) || value > 1)
    {
      return false;
    }

    result = value != 0;
    return true;
  }

  std::string read_identifier(std::string_view path, std::string_view extension)
  {
    const auto separator = path.find_last_of("/\\");
    if (separator != std::string_view::npos)
    {
      path.remove_prefix(separator + 1);
    }

    std::string id(path);
    std::ranges::transform(id, id.begin(), [](unsigned char ch)
    {
      return static_cast<char>(std::tolower(ch));
    });
    if (id.ends_with(extension))
    {
      id.resize(id.size() - extension.size());
    }

    return id;
  }

  std::string read_mission_id(const char* resource, const recv_table& table)
  {
    // Le champ repere la mission chargee, il ne sert pas a ouvrir son fichier.
    const auto* property = find_property(table, "m_iszMvMPopfileName");
    if (!property || property->m_recv_type != dpt_string || property->m_offset < 0 ||
        property->m_string_buffer_size <= 0 || property->m_string_buffer_size > MAX_PATH)
    {
      return {};
    }

    const char* path = resource + property->m_offset;
    const auto* end = static_cast<const char*>(std::memchr(path, '\0', property->m_string_buffer_size));
    return end ? read_identifier(std::string_view(path, end), ".pop") : std::string{};
  }

  const recv_table* array_table(const recv_prop* property)
  {
    if (!property || property->m_recv_type != dpt_data_table || property->m_offset < 0)
    {
      return nullptr;
    }

    return property->m_data_table;
  }

  const recv_prop* find_base_property(const recv_table& table, const char* name, int& offset)
  {
    const recv_table* current = &table;
    offset = 0;
    for (int depth = 0; current && depth < 12; ++depth)
    {
      if (const auto* property = find_property(*current, name))
      {
        return property;
      }

      const auto* base = find_property(*current, "baseclass");
      current = array_table(base);
      if (current)
      {
        offset += base->m_offset;
      }
    }

    return nullptr;
  }

  bool read_bank(mvm_hud::wave_snapshot& wave, const char* resource, const recv_table& table,
                 const bank_fields& fields, bool required)
  {
    const auto* counts = find_property(table, fields.counts);
    const auto* flags = find_property(table, fields.flags);
    const auto* icons = find_property(table, fields.icons);
    if (!required && !counts && !flags && !icons)
    {
      return true;
    }

    const auto* count_table = array_table(counts);
    const auto* flag_table = array_table(flags);
    if (!count_table || !flag_table || !count_table->m_props || !flag_table->m_props ||
        !icons || icons->m_recv_type != dpt_array || icons->m_offset < 0 || !icons->m_array_prop)
    {
      return false;
    }

    const auto& icon_property = *icons->m_array_prop;
    const int slots = count_table->m_num_of_props;
    if (slots <= 0 || slots > slots_per_bank || flag_table->m_num_of_props != slots ||
        icons->m_num_of_elements != slots || icon_property.m_recv_type != dpt_string ||
        icon_property.m_offset < 0 || icon_property.m_string_buffer_size <= 0 ||
        icon_property.m_string_buffer_size > icon_name_size ||
        icons->m_element_stride != icon_property.m_string_buffer_size)
    {
      return false;
    }

    const auto* activity = find_property(table, fields.activity);
    const auto* activity_table = array_table(activity);
    const bool has_bank_activity = activity_table && activity_table->m_props &&
                                   activity_table->m_num_of_props == slots;
    wave.has_activity = wave.has_activity && has_bank_activity;

    const char* count_base = resource + counts->m_offset;
    const char* flag_base = resource + flags->m_offset;
    const char* icon_base = resource + icons->m_offset + icon_property.m_offset;

    for (int slot = 0; slot < slots; ++slot)
    {
      int count = 0;
      int category = 0;
      if (!read_integer(count_base, &count_table->m_props[slot], count) ||
          !read_integer(flag_base, &flag_table->m_props[slot], category))
      {
        return false;
      }

      const char* icon = icon_base + slot * icons->m_element_stride;
      const auto* end = static_cast<const char*>(std::memchr(icon, '\0', icon_property.m_string_buffer_size));
      if (!end || end == icon)
      {
        continue;
      }

      std::string name(icon, end);
      if (wave.has_activity && !wave.between_waves)
      {
        bool active = false;
        wave.has_activity = read_flag(resource + activity->m_offset, &activity_table->m_props[slot], active);
        // Le HUD active une icone par nom, parfois partagee entre plusieurs categories.
        if (active && std::find(wave.active_icons.begin(), wave.active_icons.end(), name) == wave.active_icons.end())
        {
          wave.active_icons.push_back(name);
        }
      }

      if ((category & (support_flag | mission_flag)) &&
          std::ranges::find(wave.support_icons, name) == wave.support_icons.end())
      {
        wave.support_icons.push_back(name);
      }

      if ((category & support_flag) || ((category & mission_flag) && count > 0))
      {
        if (std::find(wave.support.begin(), wave.support.end(), name) == wave.support.end())
        {
          wave.support.push_back(std::move(name));
        }
      }
      else if ((category & (normal_flag | giant_flag)) && !(category & mission_flag) && count > 0)
      {
        wave.remaining += count;
        wave.enemies.push_back({std::move(name), count, (category & giant_flag) != 0});
      }
    }

    return true;
  }

  mvm_hud::wave_snapshot read_resource(const char* resource, const recv_table& table)
  {
    mvm_hud::wave_snapshot wave;
    if (!read_integer(resource, find_property(table, "m_nMannVsMachineWaveCount"), wave.current) ||
        wave.current <= 0)
    {
      return {};
    }

    wave.mission_id = read_mission_id(resource, table);
    read_integer(resource, find_property(table, "m_nMannVsMachineMaxWaveCount"), wave.maximum);
    read_integer(resource, find_property(table, "m_nMannVsMachineWaveEnemyCount"), wave.initial_enemies);
    wave.has_activity = read_flag(resource, find_property(table, "m_bMannVsMachineBetweenWaves"),
                                  wave.between_waves);
    wave.has_composition = read_bank(wave, resource, table, first_bank, true) &&
                           read_bank(wave, resource, table, second_bank, false);
    if (!wave.has_composition)
    {
      wave.enemies.clear();
      wave.support.clear();
      wave.support_icons.clear();
      wave.remaining = 0;
      wave.has_activity = false;
    }
    if (!wave.has_activity)
    {
      wave.active_icons.clear();
    }

    return wave;
  }
}

mvm_hud::wave_snapshot mvm_hud::read()
{
  auto* engine = g_interfaces.m_engine;
  auto* entities = g_interfaces.m_entity_list;
  if (!engine || !engine->is_in_game() || !entities)
  {
    return {};
  }

  const int highest_index = entities->get_highest_entity_index();
  for (int index = 1; index <= highest_index; ++index)
  {
    auto* entry = entities->get_client_networkable(index);
    if (!entry)
    {
      continue;
    }

    const auto* type = entry->get_client_class();
    if (!type || !type->m_network_name || !type->m_recv_table ||
        std::strcmp(type->m_network_name, "CTFObjectiveResource") != 0)
    {
      continue;
    }

    const auto* resource = static_cast<const char*>(entry->get_data_table_base_ptr());
    if (resource)
    {
      auto wave = read_resource(resource, *type->m_recv_table);
      if (wave.current > 0)
      {
        if (const char* level = engine->get_level_name())
        {
          wave.map_id = read_identifier(level, ".bsp");
        }
      }
      return wave;
    }
  }

  return {};
}

bool mvm_hud::read_robot_spawn(int slot, robot_spawn_sample& sample, bool confirmed_fake_player)
{
  auto* entities = g_interfaces.m_entity_list;
  if (!entities)
  {
    return false;
  }

  auto* entry = entities->get_client_networkable(slot);
  if (!entry || entry->is_dormant())
  {
    return false;
  }

  const auto* type = entry->get_client_class();
  if (!type || !type->m_network_name || !type->m_recv_table ||
      std::strcmp(type->m_network_name, "CTFPlayer") != 0)
  {
    return false;
  }

  const auto* resource = static_cast<const char*>(entry->get_data_table_base_ptr());
  if (!resource)
  {
    return false;
  }

  const auto& table = *type->m_recv_table;
  bool robot = false;
  const bool has_robot_flag = read_flag(resource, find_property(table, "m_bIsABot"), robot);
  robot_spawn_sample result;
  if (!(has_robot_flag ? robot : confirmed_fake_player))
  {
    return false;
  }

  int counter = -1;
  if (read_integer(resource, find_property(table, "m_iSpawnCounter"), counter) && counter >= 0 && counter <= 1)
  {
    result.counter = counter;
  }

  int team_offset = 0;
  int life_offset = 0;
  const auto* team_property = find_base_property(table, "m_iTeamNum", team_offset);
  const auto* life_property = find_base_property(table, "m_lifeState", life_offset);
  int team = 0;
  std::uint8_t life = 0;
  if (!read_integer(resource + team_offset, team_property, team) ||
      !read_integer(resource + life_offset, life_property, life))
  {
    return false;
  }

  constexpr int invader_team = 3;
  result.alive_invader = team == invader_team && life == life_alive;
  if (result.alive_invader)
  {
    read_flag(resource, find_property(table, "m_bIsMiniBoss"), result.giant);

    const auto* player_class = find_property(table, "m_PlayerClass");
    const auto* class_table = array_table(player_class);
    if (class_table)
    {
      const auto* class_resource = resource + player_class->m_offset;
      int class_index = 0;
      if (read_integer(class_resource, find_property(*class_table, "m_iClass"), class_index) &&
          class_index >= 1 && class_index <= 9)
      {
        result.player_class = class_index;
      }

      const auto* icon = find_property(*class_table, "m_iszClassIcon");
      if (icon && icon->m_recv_type == dpt_string && icon->m_offset >= 0 &&
          icon->m_string_buffer_size > 0 && icon->m_string_buffer_size <= MAX_PATH)
      {
        const auto* name = class_resource + icon->m_offset;
        const auto* end = static_cast<const char*>(std::memchr(name, '\0', icon->m_string_buffer_size));
        if (end)
        {
          result.icon.assign(name, end);
        }
      }
    }
  }

  sample = std::move(result);
  return true;
}
