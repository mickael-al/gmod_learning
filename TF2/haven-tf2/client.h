#pragma once

#include <atomic>

class c_client {
public:
  const char*    m_user = "user";
  usercmd_t*     m_cmd;
  c_base_player* m_local;
  c_base_weapon* m_weapon;
  vector         m_shoot_pos;
  std::atomic_bool m_exit_requested = false;
  std::atomic_bool m_unloading = false;
  bool           m_debug_build = true;
  HWND           m_hwnd = nullptr;
  view_matrix    m_view_matrix;

  void init();
  void unload();
  void on_move(usercmd_t* cmd);
};
inline c_client g_cl;
