#include "sdk.h"

void c_client::init() {
  while (!this->m_hwnd)
    this->m_hwnd = FindWindowA("Valve001", nullptr);
  while (!GetModuleHandleA("serverbrowser.dll"))
    ;
  g_utils.m_debug.open_console();

  g_modules.init();
  g_tf2.init();
  g_ui.init();
  g_hooks.init();
  g_tier0.warning("init\n");

  c_utils::debug_t::set_console_color(console_color_cyan);
  printf_s("[>] injected successfully\n");
}

void c_client::unload() {
  // let the cheat know we're unloading.
  this->m_unloading = true;

  g_hooks.unload();
  g_utils.m_debug.close_console();
}

void c_client::on_move(usercmd_t* cmd) {
  this->m_cmd = cmd;
  this->m_local = g_interfaces.m_entity_list->get_entity<c_base_player>(
      g_interfaces.m_engine->get_local_player());
}
