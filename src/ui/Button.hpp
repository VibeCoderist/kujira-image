#pragma once

#include "ui/PointerState.hpp"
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
    IconKind icon() const noexcept { return icon_; }
    void set_icon_only(bool icon_only) noexcept { icon_only_ = icon_only; }
    bool icon_only() const noexcept { return icon_only_ && icon_ != IconKind::None; }
    void set_tooltip(std::string tip) { tooltip_ = std::move(tip); }
    const std::string& tooltip() const noexcept { return tooltip_; }
    std::string effective_tooltip() const override {
        if (!tooltip_.empty()) return tooltip_;
        if (icon_only()) return label_;
        return {};
    }
    void clear_hover() noexcept override { pointer_.reset(); }

    bool wants_hand_cursor() const noexcept override {
        return visible_ && enabled_ && pointer_.hovering;
    }

    bool hovering() const noexcept { return pointer_.hovering; }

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
    std::string tooltip_;
    IconKind icon_ = IconKind::None;
    bool icon_only_ = false;
    bool active_ = false;
    bool primary_ = false;
    bool danger_hover_ = false;
    ClickCallback on_click_;
    ui::PointerState pointer_;
};

} // namespace kujira
