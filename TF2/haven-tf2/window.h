#pragma once

class c_window : public c_base_control
{
    enum class pointer_action { none, move, resize };
    pointer_action pointer_action_ = pointer_action::none;
    vector_2d pointer_offset_ = {0, 0}, preferred_size_ = {0, 0}, padding_ = {0, 0};
    int selected_tab_ = 0;
    box_t item_area_ = {0, 0, 0}, tab_area_ = {0, 0, 0}, title_area_ = {0, 0, 0};

    void paint_children();
    void update_children();

public:
    static constexpr float title_height = 17.f;

    std::deque<std::shared_ptr<c_tab>> m_tabs = {};
    float m_last_click_time = 0.f;

    c_window(const char* name, box_t area);

    void paint() override;
    void paint(bool draw_background);
    void update() override;
    void cancel_drag() { pointer_action_ = pointer_action::none; }
    vector_2d preferred_size() const { return preferred_size_; }
    box_t resize_handle() const;
    std::shared_ptr<c_tab> add_tab(const char* name);
};
