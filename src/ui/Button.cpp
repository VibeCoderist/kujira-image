#include "ui/Button.hpp"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"

#include <algorithm>

namespace kujira {

namespace {
// Fixed danger/active accents for the button widget — theme-independent by design.
constexpr Color kDangerButtonBg{206, 62, 70, 255};
constexpr Color kDangerButtonFg{255, 248, 248, 255};
constexpr Color kActiveButtonFg{245, 250, 255, 255};
} // namespace

Button::Button(std::string label, IconKind icon, ClickCallback on_click)
    : label_(std::move(label)), icon_(icon), on_click_(std::move(on_click)) {}

int Button::preferred_width(FontManager& fonts, int height) const {
    const bool show_text = !label_.empty() && !icon_only();
    int pad_x = show_text ? 12 : 8;
    int w = pad_x * 2;
    if (icon_ != IconKind::None) {
        w += 16;
        if (show_text) w += 6;
    }
    if (show_text) {
        int tw = 0, th = 0;
        fonts.measure(label_, 14, tw, th);
        w += tw;
    }
    return std::max(height, w);
}

bool Button::handle_event(const SDL_Event& e) {
    if (!visible_ || !enabled_) {
        pointer_.reset();
        return false;
    }

    if (e.type == SDL_MOUSEMOTION) {
        pointer_.track_hover(bounds_, e.motion.x, e.motion.y);
        return false;
    }

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (bounds_.contains(e.button.x, e.button.y)) {
            pointer_.press();
            return true;
        }
    }

    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
        const bool was_pressed = pointer_.release_press();
        if (was_pressed && bounds_.contains(e.button.x, e.button.y)) {
            if (on_click_) on_click_();
            return true;
        }
    }

    return false;
}

void Button::render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    if (!visible_) return;

    Color bg = theme.button_bg;
    Color fg = theme.text;

    if (primary_) {
        bg = pointer_.hovering ? theme.accent_hover : theme.accent;
        fg = theme.text_on_accent;
    } else if (danger_hover_ && pointer_.hovering) {
        bg = kDangerButtonBg;
        fg = kDangerButtonFg;
    } else if (active_) {
        bg = pointer_.hovering ? theme.accent_hover : theme.button_active;
        fg = kActiveButtonFg;
    } else if (pointer_.hovering) {
        bg = theme.button_hover;
    }

    if (!enabled_) {
        fg = theme.text_muted;
    }

    ui_draw::fill_rounded_rect(r, bounds_, 7, bg);
    if (!primary_ && !active_ && !(danger_hover_ && pointer_.hovering)) {
        ui_draw::draw_rounded_rect(r, bounds_, 7,
                                   pointer_.hovering ? theme.accent.with_alpha(120)
                                                     : theme.card_border);
    }

    const bool show_text = !label_.empty() && !icon_only();
    int icon_size = 16;
    int tw = 0, th = 0;
    if (show_text) {
        fonts.measure(label_, 14, tw, th);
    }

    int content_w = tw + (icon_ != IconKind::None ? icon_size : 0) +
                    ((icon_ != IconKind::None && show_text) ? 6 : 0);
    const int pad_x = show_text ? 10 : 6;
    int cur_x = std::max(bounds_.x + pad_x, bounds_.x + (bounds_.w - content_w) / 2);

    if (icon_ != IconKind::None) {
        Rect ibox{cur_x, bounds_.y + (bounds_.h - icon_size) / 2, icon_size, icon_size};
        vector_icons::draw(r, icon_, ibox, fg);
        cur_x += icon_size + 6;
    }

    if (show_text) {
        int ty = bounds_.y + (bounds_.h - th) / 2;
        int avail = (bounds_.x + bounds_.w - pad_x) - cur_x;
        if (avail > 8) {
            fonts.draw_text_ellipsized(r, label_, cur_x, ty, avail, 14, fg);
        }
    }
}

} // namespace kujira
