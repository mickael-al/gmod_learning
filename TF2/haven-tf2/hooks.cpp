#include "sdk.h"

void paint(uintptr_t ecx, paint_mode_t mode) {
  if (g_cl.m_unloading || g_cl.m_exit_requested.load(std::memory_order_relaxed))
    return g_hooks.m_original.paint(ecx, mode);

  g_hooks.m_original.paint(ecx, mode);

  g_cl.m_local = g_interfaces.m_entity_list->get_entity<c_base_player>(
      g_interfaces.m_engine->get_local_player());

  if (mode & PAINT_UIPANELS) {
    c_view_setup setup;
    if (g_interfaces.m_client->get_player_view(setup)) {
      view_matrix u0{}, u1{}, u2{};
      g_interfaces.m_render_view->GetMatricesForView(setup, &u0, &u1, &g_cl.m_view_matrix, &u2);
    }

    g_interfaces.m_surface->start_drawing();
    {
      g_input.poll();
      g_ui.on_paint();
    }
    g_interfaces.m_surface->finish_drawing();
  }
}

void override_view(uintptr_t ecx, c_view_setup* view) {
  g_hooks.m_original.override_view(ecx, view);
}

bool create_move(void*, float sample, usercmd_t* cmd) {
  return g_hooks.m_original.create_move(sample, cmd);
}

LRESULT wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  if (g_cl.m_unloading)
    return CallWindowProcA(g_hooks.m_original.wnd_proc, hwnd, msg, wparam, lparam);

  if (msg == WM_KEYDOWN && wparam == VK_F9) {
    g_ui.set_window_move_mode(false);
    g_cl.m_exit_requested.store(true, std::memory_order_release);
    return 0;
  }

  if (msg == WM_KILLFOCUS) {
    g_ui.set_window_move_mode(false, false);
  }

  g_input.on_wnd_proc(hwnd, msg, wparam, lparam);
  if (g_ui.is_moving_window()) {
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_MOUSEMOVE) {
      return 0;
    }
    if (msg == WM_INPUT) {
      RAWINPUTHEADER header{};
      UINT size = sizeof(header);
      const auto received = GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_HEADER,
                                            &header, &size, sizeof(header));
      if (received == sizeof(header) && header.dwType == RIM_TYPEMOUSE) {
        return DefWindowProcA(hwnd, msg, wparam, lparam);
      }
    }
  }

  return CallWindowProcA(g_hooks.m_original.wnd_proc, hwnd, msg, wparam, lparam);
}

void run_command(c_prediction* _this, c_base_entity* player, usercmd_t* cmd,
                 CMoveHelper* move_helper) {
  g_hooks.m_original.run_command(_this, player, cmd, move_helper);
  if (move_helper)
    g_interfaces.m_move_helper = move_helper;
}

void frame_stage(void* _this, client_frame_stage_t stage) {
  g_cl.m_local = g_interfaces.m_entity_list->get_entity<c_base_player>(
      g_interfaces.m_engine->get_local_player());
  g_hooks.m_original.frame_stage(_this, stage);
}

void lock_cursor(uintptr_t ecx) {
  if (!g_cl.m_unloading && g_ui.is_moving_window() && g_interfaces.m_surface) {
    g_interfaces.m_surface->unlock_cursor();
    return;
  }
  g_hooks.m_original.lock_cursor(ecx);
}

void calc_view_model(uintptr_t ecx, c_base_player* owner, const vector& eye_position,
                     vector& eye_angles) {
  g_hooks.m_original.calc_view_model(ecx, owner, eye_position, eye_angles);
}

void estimate_abs_velocity(uintptr_t ecx, vector& vel) noexcept {
  g_hooks.m_original.estimate_abs_velocity(ecx, vel);
}

void c_hooks::init() {
  MH_Initialize();

  MH_CreateHook(g_modules.get("client.dll")
                    .get_sig("40 53 48 83 EC 30 0F 29 74 24 20 49 8B D8")
                    .as<void*>(),
                create_move, reinterpret_cast<void**>(&this->m_original.create_move));
  MH_CreateHook(c_utils::get_virtual_function<void*>(g_interfaces.m_engine_vgui, 14), paint,
                reinterpret_cast<void**>(&this->m_original.paint));
  MH_CreateHook(c_utils::get_virtual_function<void*>(g_interfaces.m_prediction, 17),
                run_command, reinterpret_cast<void**>(&this->m_original.run_command));

  this->m_original.wnd_proc = reinterpret_cast<WNDPROC>(
      SetWindowLongPtr(g_cl.m_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(wnd_proc)));
  MH_CreateHook(c_utils::get_virtual_function<void*>(g_interfaces.m_surface,
                                                     e_indexes::index_lock_cursor),
                lock_cursor, reinterpret_cast<void**>(&this->m_original.lock_cursor));
  MH_CreateHook(c_utils::get_virtual_function<void*>(g_interfaces.m_client, 35), frame_stage,
                reinterpret_cast<void**>(&this->m_original.frame_stage));
  MH_CreateHook(c_utils::get_virtual_function<void*>(g_interfaces.m_client_mode, 16),
                override_view, reinterpret_cast<void**>(&this->m_original.override_view));
  MH_CreateHook(g_modules.get("client.dll")
                    .get_sig("55 8B EC 83 EC 70 8B 55 0C 53 8B 5D 08 89 4D FC 8B 02 89 45 E8 "
                             "8B 42 04 89 45 EC 8B 42 "
                             "08 89 45 F0 56 57")
                    .as<void*>(),
                calc_view_model, reinterpret_cast<void**>(&this->m_original.calc_view_model));

  MH_CreateHook(g_modules.get("client.dll")
                    .get_sig("55 8B EC 83 EC ? 56 8B F1 E8 ? ? ? ? 3B F0 75 ? 8B CE E8 ? ? ? ? "
                             "8B 45 ? D9 86 ? ? ? ? "
                             "D9 18 D9 86 ? ? ? ? D9 58 ? D9 86 ? ? ? ? D9 58 ? 5E 8B E5 5D C2")
                    .as<void*>(),
                estimate_abs_velocity,
                reinterpret_cast<void**>(&this->m_original.estimate_abs_velocity));

  MH_EnableHook(MH_ALL_HOOKS);
}

void c_hooks::unload() {
  MH_DisableHook(MH_ALL_HOOKS);
  MH_RemoveHook(MH_ALL_HOOKS);
  MH_Uninitialize();
  SetWindowLongPtr(g_cl.m_hwnd, GWLP_WNDPROC,
                   reinterpret_cast<LONG_PTR>(this->m_original.wnd_proc));
}
