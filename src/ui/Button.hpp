#pragma once

#include "ui/VectorIcons.hpp"
#include "ui/Widget.hpp"

#include <functional>
#include <string>

namespace kujira {

class Button : public Widget {
public:
    using ClickCallback = std::function<void()>;

    Button() = default;
    Button(std::string label, IconKind icon = IconKind::None, ClickCallback on_click = {});

    void set_label(std::string label) { label_ = std::move(label); }
    const std::string& label() const noexcept { return label_; }

    void set_icon(IconKind icon) noexcept { icon_ = icon; }
    void set_active(bool active) noexcept { active_ = active; }
    bool active() const noexcept { return active_; }

    void set_primary(bool primary) noexcept { primary_ = primary; }
    void set_danger_hover(bool danger) noexcept { danger_hover_ = danger; }
    void set_on_click(ClickCallback cb) { on_click_ = std::move(cb); }

    int preferred_width(FontManager& fonts, int height) const;

    bool handle_event(const SDL_Event& e) override;
    void render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) override;

private:
    std::string label_;
    IconKind icon_ = IconKind::None;
    bool active_ = false;
    bool primary_ = false;
    bool danger_hover_ = false;
    ClickCallback on_click_;
};

} // namespace kujira
