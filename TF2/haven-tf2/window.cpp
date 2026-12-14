#include "sdk.h"

#include <algorithm>

c_window::c_window(const char* name, box_t area) {
  this->m_type   = e_control_type::CONTROL_TYPE_WINDOW;
  this->m_name   = name;
  this->m_area   = area;
  this->padding_ = {5, 5};
}

void c_window::paint() {
  this->paint(true);
}

void c_window::paint(bool draw_background) {
  const float opacity = g_ui.opacity();

  // set our areas.
  this->title_area_ = {this->m_area.m_x, this->m_area.m_y, this->m_area.m_w, title_height};

  // align with left side.
  this->tab_area_ = {this->m_area.m_x, this->title_area_.m_y + (this->title_area_.m_h), 70,
                     this->m_area.m_h - (this->title_area_.m_h)};

  // align with tab area.
  this->item_area_ = {this->tab_area_.m_x + (this->tab_area_.m_w), this->tab_area_.m_y,
                      this->m_area.m_w - (this->tab_area_.m_w), this->tab_area_.m_h};

  // background.
  if (draw_background && this->m_area.m_h > title_height) {
    g_ui.m_draw.filled_rect({this->m_area.m_x, this->m_area.m_y + title_height, this->m_area.m_w,
                            this->m_area.m_h - title_height}, color(25, 27, 27, 255 * opacity));
  }
  // g_ui.m_draw.outlined_rect( this->m_area, { 55, 55, 55 } );
  //
  //// inner background.
  // g_ui.m_draw.filled_rect( this->item_area_, { 45, 45, 45 } );
  // g_ui.m_draw.outlined_rect( this->item_area_, { 65, 65, 65 } );
  //
  //// title.
  g_ui.m_draw.filled_rect(this->title_area_, color(27, 29, 29, 255 * opacity));
  // g_ui.m_draw.outlined_rect( this->title_area_, { 65, 65, 65 } );

  // temp. until we support vertical alignment.
  const auto text_size = g_ui.m_draw.get_text_size(this->m_name, g_render.m_fonts.menu.title);

  g_ui.m_theme.m_a = 100 * opacity;
  g_ui.m_draw.text(
      g_render.m_fonts.menu.title,
      {this->title_area_.m_x + (this->title_area_.m_w * 0.5f),
       this->title_area_.m_y + (this->title_area_.m_h * 0.5f) - (text_size.m_y * 0.5f)},
      this->m_name, g_ui.m_theme, e_text_alignment::text_align_center);
  g_ui.m_theme.m_a = 255;

  // tabs.
  // if ( !this->m_tabs.empty( ) ) {
  //	g_ui.m_draw.filled_rect( this->tab_area_, { 40, 40, 40 } );
  //	g_ui.m_draw.outlined_rect( this->tab_area_, { 65, 65, 65 } );
  //}

  this->paint_children();
}

box_t c_window::resize_handle() const {
  const auto& area = this->m_area;
  constexpr float handle_size = 14.f;
  const float width = (std::min)(area.m_w, handle_size);
  const float height = (std::min)(area.m_h, handle_size);
  return {area.m_x + area.m_w - width, area.m_y + area.m_h - height, width, height};
}

void c_window::update() {
  auto& area = this->m_area;
  const box_t title{area.m_x, area.m_y, area.m_w, title_height};
  const auto mouse = g_input.m_mouse_pos;
  const bool pressed = g_input.key_pressed(VK_LBUTTON);
  if (!g_input.key_down(VK_LBUTTON)) {
    this->cancel_drag();
  } else if (pressed) {
    if (g_input.hovering(this->resize_handle())) {
      this->pointer_action_ = pointer_action::resize;
      this->pointer_offset_ = {mouse.m_x - area.m_x - area.m_w, mouse.m_y - area.m_y - area.m_h};
    } else if (g_input.hovering(title)) {
      this->pointer_action_ = pointer_action::move;
      this->pointer_offset_ = {mouse.m_x - area.m_x, mouse.m_y - area.m_y};
    }
  }

  if (this->pointer_action_ != pointer_action::none) {
    int width = 0;
    int height = 0;
    if (g_interfaces.m_engine) {
      g_interfaces.m_engine->get_screen_size(width, height);
    }

    constexpr float margin = 12.f;
    const auto x = mouse.m_x - this->pointer_offset_.m_x;
    const auto y = mouse.m_y - this->pointer_offset_.m_y;
    const bool has_viewport = width > 0 && height > 0;
    if (this->pointer_action_ == pointer_action::move) {
      if (has_viewport) {
        const auto max_x = (std::max)(0.f, static_cast<float>(width) - area.m_w - margin);
        const auto max_y = (std::max)(0.f, static_cast<float>(height) - area.m_h - margin);
        area.m_x = std::clamp(x, 0.f, max_x);
        area.m_y = std::clamp(y, 0.f, max_y);
      } else {
        area.m_x = (std::max)(x, 0.f);
        area.m_y = (std::max)(y, 0.f);
      }
    } else if (!pressed && (x - area.m_x != area.m_w || y - area.m_y != area.m_h)) {
      constexpr float min_width = 220.f;
      constexpr float min_height = 155.f;
      auto new_width = (std::max)(min_width, x - area.m_x);
      auto new_height = (std::max)(min_height, y - area.m_y);
      if (has_viewport) {
        const auto max_width = (std::max)(1.f, static_cast<float>(width) - area.m_x - margin);
        const auto max_height = (std::max)(1.f, static_cast<float>(height) - area.m_y - margin);
        new_width = (std::min)(new_width, max_width);
        new_height = (std::min)(new_height, max_height);
      }
      this->preferred_size_ = {new_width, new_height};
    }
  }

  if (pressed && g_input.hovering(area)) {
    this->m_last_click_time = g_ui.m_current_time;
  }

  this->update_children();
}

void c_window::paint_children() {
  if (this->m_tabs.empty())
    return;

  for (const auto& child : this->m_tabs)
    child->paint();
}

void c_window::update_children() {
  if (this->m_tabs.empty())
    return;

  for (auto i = 0; i < this->m_tabs.size(); i++) {
    const auto& child = this->m_tabs[i];

    // pass our item area to the child.
    child->m_item_area = this->item_area_;

    // handle position.
    child->m_area = {this->tab_area_.m_x, this->tab_area_.m_y,
                     this->tab_area_.m_w - (this->padding_.m_x), 25};

    // we have to do this to account for padding.
    child->m_area.m_y += i * (child->m_area.m_h);

    // we clicked our child.
    if (g_input.hovering(child->m_area) && g_input.key_pressed(VK_LBUTTON))
      this->selected_tab_ = i;

    child->m_enabled = this->selected_tab_ == i;
    child->update();
  }
}

std::shared_ptr<c_tab> c_window::add_tab(const char* name) {
  auto tab = std::make_shared<c_tab>(name);

  this->m_tabs.emplace_back(tab);

  return tab;
}
