#pragma once

#include "ui/PointerState.hpp"
#include "ui/Widget.hpp"

#include <functional>
#include <string>

namespace kujira {

// Smooth horizontal slider widget used for the Gallery Image Size Bar and Edit filter sliders.
class Slider : public Widget {
public:
    using ChangeCallback = std::function<void(float)>;

    Slider() = default;
    Slider(float min_val, float max_val, float initial_val, std::string label = {});

    void set_range(float min_val, float max_val) noexcept;
    void set_value(float val, bool notify = false);
    float value() const noexcept { return value_; }

    void set_label(std::string label) { label_ = std::move(label); }
    void set_on_change(ChangeCallback cb) { on_change_ = std::move(cb); }
    void set_show_value(bool show) noexcept { show_value_ = show; }

    bool dragging() const noexcept { return pointer_.dragging; }
    bool wants_hand_cursor() const noexcept override {
        return visible_ && enabled_ && (pointer_.hovering || pointer_.dragging);
    }

    bool handle_event(const SDL_Event& e) override;
    void render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) override;

private:
    Rect track_rect(FontManager* fonts) const;
    void update_from_x(int mx);

    float min_val_ = 0.0f;
    float max_val_ = 100.0f;
    float value_ = 50.0f;
    std::string label_;
    bool show_value_ = false;
    ui::PointerState pointer_;
    int cached_track_x_ = 0;
    int cached_track_w_ = 1;
    ChangeCallback on_change_;
};

} // namespace kujira
