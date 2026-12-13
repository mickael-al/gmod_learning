#include "sdk.h"

#include <chrono>
#include <cstdio>

namespace {
const char* bot_count_text(std::chrono::steady_clock::time_point now) {
  static auto next_update = (std::chrono::steady_clock::time_point::min)();
  static char text[48];

  auto* engine = g_interfaces.m_engine;
  if (!engine || !engine->is_in_game()) {
    next_update = (std::chrono::steady_clock::time_point::min)();
    return "Bots connectes : --";
  }

  if (now >= next_update) {
    int bots = 0;
    const int max_clients = engine->get_max_clients();
    for (int slot = 1; slot <= max_clients; ++slot) {
      player_info_t player{};
      if (engine->get_player_info(slot, &player) &&
          player.m_fake_player && !player.m_is_hltv && !player.m_is_replay) {
        ++bots;
      }
    }

    std::snprintf(text, sizeof(text), "Bots connectes : %d", bots);
    next_update = now + std::chrono::milliseconds(500);
  }

  return text;
}
} // namespace

void key_bind_t::update() {
  type = std::clamp(type, 0, static_cast<int>(this->key_bind_types_.size()));

  switch (type) {
    case key_bind_type_always:
      enabled = true;
      break;
    case key_bind_type_hold:
      enabled = g_input.key_down(key);
      break;
    case key_bind_type_toggle: {
      if (g_input.key_pressed_prestine(key))
        enabled = !enabled;
    } break;
    case key_bind_type_off_key:
      enabled = !GetAsyncKeyState(key);
      break;
    default:
      enabled = true;
      break;
  }
}

void c_ui::init() {
  this->m_draw.init();
  this->add_window("TF2", {290, 50, 240, 66});
}

void c_ui::on_paint() {
  const auto now = std::chrono::steady_clock::now();
  static const auto time_origin = now;
  this->m_current_time = std::chrono::duration<float>(now - time_origin).count();

  // no windows.
  if (this->m_windows.empty())
    return;

  if (g_input.key_pressed(VK_INSERT))
    this->m_open = !this->m_open;

  if (this->m_open) {
    this->m_fade = fminf(this->m_fade + 0.01f, 1.f);
  } else {
    this->m_fade = fmaxf(this->m_fade - 0.01f, 0.f);
  }

  if (this->m_open && g_ui.m_fade == 1.f)
    for (const auto& window : this->m_windows)
      window->update();

  if (this->m_fade != 0.f) {
    for (const auto& window : this->m_windows) {
      window->paint();
    }

    const auto& area = this->m_windows.front()->m_area;
    this->m_draw.text(this->m_draw.fonts.main, {area.m_x + 12.f, area.m_y + 30.f},
                      bot_count_text(now), {255, 255, 255, static_cast<int>(255.f * this->m_fade)},
                      e_text_alignment::text_align_left);
  }

  if (!this->m_open)
    return;

  // sort based on the last time we clicked the window.
  std::ranges::sort(this->m_windows, [&](const std::shared_ptr<c_window>& first,
                                         const std::shared_ptr<c_window>& second) {
    return first->m_last_click_time < second->m_last_click_time;
  });

  draw_cursor();
}

std::shared_ptr<c_window> c_ui::add_window(const char* name, box_t area) {
  auto window = std::make_shared<c_window>(name, area);

  // place our window into the list.
  this->m_windows.emplace_back(window);

  return window;
}

void c_ui::draw_cursor() {
  g_ui.m_draw.filled_rect({g_input.m_mouse_pos.m_x - 4, g_input.m_mouse_pos.m_y - 4, 8, 8},
                          {70, 70, 70});
  g_ui.m_draw.outlined_rect({g_input.m_mouse_pos.m_x - 4, g_input.m_mouse_pos.m_y - 4, 8, 8},
                            {85, 85, 85});
}

void c_ui::draw_t::init() {
  // init draw functions.
  this->filled_rect   = c_render::filled_rect;
  this->outlined_rect = c_render::outlined_rect;
  this->text          = c_render::text;
  this->get_text_size = c_render::get_text_size;

  // init fonts.
  this->fonts.main    = g_render.m_fonts.menu.main;
  this->fonts.title   = g_render.m_fonts.menu.title;
  this->fonts.tabs    = g_render.m_fonts.menu.tabs;
  this->fonts.tooltip = g_render.m_fonts.menu.tooltip;
}
