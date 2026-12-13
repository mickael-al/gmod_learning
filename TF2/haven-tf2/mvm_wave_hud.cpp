#include "pch.h"
#include "sdk.h"
#include "mvm_wave_hud.h"

#include <algorithm>
#include <cstring>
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

  const recv_prop* find_hud_property(const recv_table& table, const char* name)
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

  bool read_number(const char* resource, const recv_prop* property, int& result)
  {
    if (!property || property->m_recv_type != dpt_int || property->m_offset < 0)
    {
      return false;
    }

    std::memcpy(&result, resource + property->m_offset, sizeof(result));
    return true;
  }

  const recv_table* array_table(const recv_prop* property)
  {
    if (!property || property->m_recv_type != dpt_data_table || property->m_offset < 0)
    {
      return nullptr;
    }

    return property->m_data_table;
  }

  bool read_bank(mvm_hud::wave_snapshot& wave, const char* resource, const recv_table& table,
                 const char* count_name, const char* flags_name, const char* icon_name, bool required)
  {
    const auto* counts = find_hud_property(table, count_name);
    const auto* flags = find_hud_property(table, flags_name);
    const auto* icons = find_hud_property(table, icon_name);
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

    const char* count_base = resource + counts->m_offset;
    const char* flag_base = resource + flags->m_offset;
    const char* icon_base = resource + icons->m_offset + icon_property.m_offset;

    for (int slot = 0; slot < slots; ++slot)
    {
      int count = 0;
      int category = 0;
      if (!read_number(count_base, &count_table->m_props[slot], count) ||
          !read_number(flag_base, &flag_table->m_props[slot], category))
      {
        return false;
      }

      const char* icon = icon_base + slot * icons->m_element_stride;
      const auto* end = static_cast<const char*>(std::memchr(icon, '\0', icon_property.m_string_buffer_size));
      if (!end || end == icon)
      {
        continue;
      }

      std::string label(icon, end);
      std::replace(label.begin(), label.end(), '_', ' ');
      if ((category & support_flag) || ((category & mission_flag) && count > 0))
      {
        if (std::find(wave.support.begin(), wave.support.end(), label) == wave.support.end())
        {
          wave.support.push_back(std::move(label));
        }
      }
      else if ((category & (normal_flag | giant_flag)) && !(category & mission_flag) && count > 0)
      {
        wave.remaining += count;
        wave.enemies.push_back({std::move(label), count, (category & giant_flag) != 0});
      }
    }

    return true;
  }

  mvm_hud::wave_snapshot read_resource(const char* resource, const recv_table& table)
  {
    mvm_hud::wave_snapshot wave;
    if (!read_number(resource, find_hud_property(table, "m_nMannVsMachineWaveCount"), wave.current) ||
        wave.current <= 0)
    {
      return {};
    }

    read_number(resource, find_hud_property(table, "m_nMannVsMachineMaxWaveCount"), wave.maximum);
    read_number(resource, find_hud_property(table, "m_nMannVsMachineWaveEnemyCount"), wave.initial_enemies);
    wave.has_composition = read_bank(wave, resource, table, "m_nMannVsMachineWaveClassCounts",
                                     "m_nMannVsMachineWaveClassFlags", "m_iszMannVsMachineWaveClassNames", true) &&
                           read_bank(wave, resource, table, "m_nMannVsMachineWaveClassCounts2",
                                     "m_nMannVsMachineWaveClassFlags2", "m_iszMannVsMachineWaveClassNames2", false);
    if (!wave.has_composition)
    {
      wave.enemies.clear();
      wave.support.clear();
      wave.remaining = 0;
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
      return read_resource(resource, *type->m_recv_table);
    }
  }

  return {};
}
