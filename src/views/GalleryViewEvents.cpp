#include "views/GalleryView.hpp"
#include "core/I18n.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "media/Exif.hpp"
#include "media/ThumbCache.hpp"
#include "platform/Platform.hpp"
#include "ui/FontManager.hpp"
#include "ui/MenuModel.hpp"
#include "ui/MouseState.hpp"
#include "ui/Theme.hpp"
#include "ui/VectorIcons.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <unordered_map>

namespace kujira {
void GalleryView::open_context_menu(size_t item_idx, int mx, int my, const Rect& viewport) {
    if (item_idx >= items_.size()) {
        close_context_menu();
        return;
    }
    const auto& item = items_[item_idx];
    const bool is_archive_member =
        (!item.previews.empty() && item.previews[0].is_archive_member());
    const bool is_media = is_media_kind(item.kind);
    const bool is_container = (item.kind == ItemKind::Directory || item.kind == ItemKind::Archive);
    const int sel_n = selection_mode_ ? selected_count() : 0;
    const bool multi_selected =
        (sel_n > 1 && item_idx < selected_.size() && selected_[item_idx]);
    const std::string count_suffix =
        multi_selected ? (" (" + std::to_string(sel_n) + ")") : std::string{};

    ctx_rows_.clear();
    auto add = [&](GalleryContextAction act, std::string label, IconKind icon,
                   bool danger = false, bool sep = false) {
        MenuItemRow row;
        row.action = static_cast<int>(act);
        row.label = std::move(label);
        row.icon = icon;
        row.danger = danger;
        row.separator_before = sep;
        ctx_rows_.push_back(std::move(row));
    };

    if (!multi_selected) {
        add(GalleryContextAction::Open,
            item.kind == ItemKind::Video ? tr("ctx.play_video", "Play Video")
                                         : tr("ctx.open", "Open"),
            item.kind == ItemKind::Video ? IconKind::Play : IconKind::Folder);

        if (is_container) {
            add(GalleryContextAction::ReadAsComic, tr("ctx.read_comic", "Read as Comic"),
                IconKind::StripMode);
        }
    }
    if ((is_media && !is_archive_member) || multi_selected) {
        add(GalleryContextAction::ToggleFavorite, tr("btn.favorite") + count_suffix,
            (!multi_selected && item.favorite) ? IconKind::HeartFilled : IconKind::Heart);
        if (!selection_mode_) {
            add(GalleryContextAction::SelectItem, tr("ctx.select", "Select"), IconKind::Save);
        }
    }

    if (!is_archive_member) {
        if (!multi_selected) {
            add(GalleryContextAction::Rename, tr("ctx.rename", "Rename (F2)"), IconKind::Edit, false, true);
        }
        if (is_media || multi_selected) {
            add(GalleryContextAction::CopyTo, tr("btn.copy_to") + count_suffix, IconKind::Folder,
                false, multi_selected);
            add(GalleryContextAction::MoveTo, tr("btn.move_to", "Move to...") + count_suffix,
                IconKind::Folder);
        }
    }
    if (!multi_selected) {
        add(GalleryContextAction::RevealInFolder, tr("menu.open_folder"), IconKind::Folder, false,
            is_archive_member);
    }

    if ((is_media && !is_archive_member) || multi_selected) {
        add(GalleryContextAction::TrashItem, tr("menu.trash_image") + count_suffix, IconKind::Trash,
            true, true);
    }

    ctx_rect_ = ui::layout_menu(ctx_rows_, mx, my, 248, viewport);
    ctx_open_ = true;
    ctx_item_index_ = static_cast<int>(item_idx);
    ctx_hover_ = -1;
    ctx_pressed_ = -1;
}

bool GalleryView::handle_event(const SDL_Event& e, const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    scrollbar_.set_bounds(Rect{viewport.x + viewport.w - gl.scrollbar_w, viewport.y,
                           gl.scrollbar_w, viewport.h});
    scrollbar_.set_metrics(scroll_y_, viewport.h, gl.content_h);

    if (handle_context_menu_input(e, viewport)) return true;
    if (handle_autoscroll_input(e, viewport)) return true;
    if (handle_middle_button_input(e, viewport)) return true;
    if (handle_scroll_wheel_touch_input(e, viewport)) return true;
    if (handle_pointer_motion_input(e, viewport)) return true;
    if (handle_left_button_input(e, viewport)) return true;
    if (handle_key_input(e, viewport)) return true;
    return false;
}

void GalleryView::activate_context_row(int hit) {
    const int n = static_cast<int>(ctx_rows_.size());
    if (hit < 0 || hit >= n) {
        close_context_menu();
        return;
    }
    GalleryContextAction act =
        static_cast<GalleryContextAction>(ctx_rows_[static_cast<size_t>(hit)].action);
    int ti = ctx_item_index_;
    close_context_menu();
    if (ti >= 0 && static_cast<size_t>(ti) < items_.size() && callbacks_.on_context_action) {
        callbacks_.on_context_action(static_cast<size_t>(ti),
                                   items_[static_cast<size_t>(ti)], act);
    }
}

bool GalleryView::handle_context_menu_key(const SDL_Event& e) {
    if (!ctx_open_ || e.type != SDL_KEYDOWN) return false;
    const SDL_Keycode key = e.key.keysym.sym;
    const int n = static_cast<int>(ctx_rows_.size());
    if (n == 0) return true;
    if (key == SDLK_DOWN || key == SDLK_UP) {
        if (key == SDLK_DOWN) {
            ctx_hover_ = (ctx_hover_ < 0) ? 0 : std::min(n - 1, ctx_hover_ + 1);
        } else {
            ctx_hover_ = (ctx_hover_ < 0) ? (n - 1) : std::max(0, ctx_hover_ - 1);
        }
        return true;
    }
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        activate_context_row(ctx_hover_);
        return true;
    }
    if (key == SDLK_ESCAPE) {
        close_context_menu();
        return true;
    }
    return false;
}

bool GalleryView::handle_context_menu_input(const SDL_Event& e, const Rect& viewport) {
    if (ctx_open_) {
        if (e.type == SDL_MOUSEMOTION) {
            ctx_hover_ = ui::menu_hit_index(ctx_rows_, e.motion.x, e.motion.y);
            return ctx_rect_.contains(e.motion.x, e.motion.y);
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            const int hit = ui::menu_hit_index(ctx_rows_, e.button.x, e.button.y);
            if (hit >= 0) {
                ctx_pressed_ = hit;
                return true;
            }
            close_context_menu();
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
            const int pressed = ctx_pressed_;
            ctx_pressed_ = -1;
            const int hit = ui::menu_hit_index(ctx_rows_, e.button.x, e.button.y);
            if (pressed >= 0 && hit == pressed) {
                activate_context_row(hit);
            } else if (!ctx_rect_.contains(e.button.x, e.button.y)) {
                close_context_menu();
            }
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT) {
            int idx = hit_test_item(e.button.x, e.button.y, viewport, nullptr);
            if (context_menu_enabled_ && idx >= 0) {
                open_context_menu(static_cast<size_t>(idx), e.button.x, e.button.y, viewport);
            } else {
                close_context_menu();
            }
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_MIDDLE) {
            const bool inside = ctx_rect_.contains(e.button.x, e.button.y);
            close_context_menu();
            return inside;
        }
        if (e.type == SDL_MOUSEWHEEL || e.type == SDL_FINGERDOWN) {
            close_context_menu();
        }
    }

    if (context_menu_enabled_ && e.type == SDL_MOUSEBUTTONDOWN &&
        e.button.button == SDL_BUTTON_RIGHT && viewport.contains(e.button.x, e.button.y)) {
        int idx = hit_test_item(e.button.x, e.button.y, viewport, nullptr);
        if (idx < 0 && selection_mode_ && selected_count() > 0) {
            for (size_t i = 0; i < items_.size() && i < selected_.size(); ++i) {
                if (selected_[i]) {
                    idx = static_cast<int>(i);
                    break;
                }
            }
        }
        if (idx >= 0) {
            autoscroll_.active = false;
            cancel_marquee();
            mouse_drag_armed_ = false;
            mouse_dragging_ = false;
            hovered_index_ = idx;
            open_context_menu(static_cast<size_t>(idx), e.button.x, e.button.y, viewport);
            return true;
        }
    }
    return false;
}

bool GalleryView::handle_autoscroll_input(const SDL_Event& e, const Rect& viewport) {
    if (autoscroll_.active) {
        if (e.type == SDL_MOUSEMOTION) {
            autoscroll_.cur_x = e.motion.x;
            autoscroll_.cur_y = e.motion.y;
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_FINGERDOWN) {
            autoscroll_.active = false;
            return true;
        }
        if (e.type == SDL_MOUSEWHEEL) {
            autoscroll_.active = false;
        }
    }
    return false;
}

bool GalleryView::handle_middle_button_input(const SDL_Event& e, const Rect& viewport) {
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_MIDDLE &&
        viewport.contains(e.button.x, e.button.y)) {
        autoscroll_.active = true;
        autoscroll_.origin_x = e.button.x;
        autoscroll_.origin_y = e.button.y;
        autoscroll_.cur_x = e.button.x;
        autoscroll_.cur_y = e.button.y;
        scroll_vel_ = 0.0;
        wheel_smooth_active_ = false;
        touch_coasting_ = false;
        mouse_drag_armed_ = false;
        mouse_dragging_ = false;
        hovered_index_ = -1;
        hovered_header_ = -1;
        hover_heart_ = false;
        pressed_index_ = -1;
        pressed_header_ = -1;
        pressed_heart_ = false;
        return true;
    }
    return false;
}

void GalleryView::clear_pointer_highlights() {
    hovered_index_ = -1;
    hovered_header_ = -1;
    hover_header_select_ = false;
    hover_heart_ = false;
    pressed_index_ = -1;
    pressed_header_ = -1;
    pressed_header_select_ = false;
    pressed_heart_ = false;
}

bool GalleryView::handle_scroll_wheel_touch_input(const SDL_Event& e, const Rect& viewport) {
    if (scrollbar_.handle_event(e)) {
        return true;
    }

    if (e.type == SDL_MOUSEWHEEL) {
        const double raw_wy = (e.wheel.preciseY != 0.0f)
                                  ? static_cast<double>(e.wheel.preciseY)
                                  : static_cast<double>(e.wheel.y);
        if (std::abs(raw_wy) < 1e-6) return true;
        if (platform::is_ctrl_pressed()) {
            if (file_manager_mode_) {
                return true; // Fixed 64x64 compact icon size in file-manager mode
            }
            const MouseState mouse = mouse_state();
            const double wy = reverse_zoom_ ? -raw_wy : raw_wy;
            tile_size_f_ = std::clamp(tile_size_f_ + wy * 24.0, 110.0, 400.0);
            int next_size = static_cast<int>(std::lround(tile_size_f_));
            if (next_size != tile_size_) {
                set_tile_size(next_size, viewport.w, viewport.h,
                              static_cast<double>(mouse.y - viewport.y));
                if (callbacks_.on_tile_size_changed) callbacks_.on_tile_size_changed(tile_size_);
            }
            return true;
        }
        const bool has_fractional =
            (std::abs(raw_wy - std::round(raw_wy)) > 1e-4) ||
            (std::abs(raw_wy) > 0.0 && std::abs(raw_wy) < 0.99);
        const bool is_touchpad =
            (platform::current_scroll_source() == platform::ScrollInputSource::Touchpad) ||
            has_fractional;
        double wy = reverse_scroll_ ? -raw_wy : raw_wy;
        const GridLayout& gl = ensure_layout(viewport);
        const double max_y = std::max(0.0, gl.content_h - viewport.h);
        if (!wheel_smooth_active_) {
            wheel_target_y_ = scroll_y_;
            scroll_vel_ = 0.0;
        }
        double step_px = 0.0;
        if (is_touchpad) {
            // Velocity-based acceleration + fast 48 rad/s spring to smooth X11-to-VSync event cadence
            // without perceptible momentum.
            const uint32_t now_ms = SDL_GetTicks();
            const uint32_t gap_ms = (tp_wheel_last_ms_ > 0 && now_ms >= tp_wheel_last_ms_)
                                        ? (now_ms - tp_wheel_last_ms_)
                                        : 200;
            if (gap_ms > 180) tp_wheel_vel_ema_ = 0.0;
            const double dt = std::clamp(static_cast<double>(gap_ms) / 1000.0, 0.005, 0.25);
            tp_wheel_last_ms_ = now_ms;
            const double inst_v = std::abs(wy) / dt;
            tp_wheel_vel_ema_ = (tp_wheel_vel_ema_ < 0.01)
                                    ? inst_v
                                    : (0.55 * tp_wheel_vel_ema_ + 0.45 * inst_v);
            constexpr double kAccelKnee = 6.0;
            const double accel_gain =
                (tp_wheel_vel_ema_ > kAccelKnee)
                    ? (1.0 + static_cast<double>(touchpad_accel_) * ((tp_wheel_vel_ema_ - kAccelKnee) / 24.0))
                    : 1.0;
            step_px = wy * accel_gain * 60.0 * static_cast<double>(touchpad_speed_);
            wheel_omega_ = 48.0;
        } else {
            step_px = wy * 105.0 * static_cast<double>(wheel_speed_);
            wheel_omega_ = 18.0;
        }
        wheel_target_y_ = std::clamp(wheel_target_y_ - step_px, 0.0, max_y);
        wheel_smooth_active_ = true;
        touch_coasting_ = false;
        return true;
    }

    const int win_w = viewport.x + viewport.w;
    const int win_h = viewport.y + viewport.h;

    if (e.type == SDL_FINGERDOWN) {
        const int count = touch_tracker_.on_finger_down(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, win_w, win_h);
        scroll_vel_ = 0.0;
        wheel_smooth_active_ = false;
        touch_coasting_ = false;
        mouse_drag_armed_ = false;
        mouse_dragging_ = false;
        if (count == 1 && !touch_pinching_) {
            touch_dragging_ = false;
            touch_total_move_ = 0.0;
            touch_vel_ema_ = 0.0;
            touch_last_ms_ = SDL_GetTicks();
            return false; // Allow single-finger tap to resolve unless dragged or 2nd finger joins
        }
        // Two or more fingers on screen: enter pinch mode and cancel ALL highlight/selection!
        touch_pinching_ = true;
        touch_dragging_ = false;
        touch_vel_ema_ = 0.0;
        clear_pointer_highlights();
        tile_size_f_ = static_cast<double>(tile_size_);
        return true;
    }

    if (e.type == SDL_FINGERMOTION) {
        double dx_norm = 0.0, dy_norm = 0.0, scale = 1.0, cx_px = 0.0, cy_px = 0.0;
        const bool got_pinch = touch_tracker_.on_finger_motion(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, e.tfinger.dx, e.tfinger.dy,
            win_w, win_h, dx_norm, dy_norm, scale, cx_px, cy_px);
        if (touch_tracker_.active_count() >= 2 || touch_pinching_) {
            touch_pinching_ = true;
            touch_dragging_ = false;
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
            touch_vel_ema_ = 0.0;
            clear_pointer_highlights();
            if (got_pinch) {
                tile_size_f_ = std::clamp(tile_size_f_ * scale, 110.0, 400.0);
                int next_size = static_cast<int>(std::lround(tile_size_f_));
                if (next_size != tile_size_) {
                    const double anchor_y = std::clamp(
                        cy_px - static_cast<double>(viewport.y),
                        0.0, static_cast<double>(viewport.h));
                    set_tile_size(next_size, viewport.w, viewport.h, anchor_y);
                    if (callbacks_.on_tile_size_changed) callbacks_.on_tile_size_changed(tile_size_);
                }
            }
            return true;
        }
        const double dy = dy_norm * static_cast<double>(win_h);
        scroll_y_ -= dy;
        clamp_scroll(viewport);
        touch_total_move_ += std::abs(dy);
        if (touch_total_move_ > 8.0) {
            touch_dragging_ = true;
            clear_pointer_highlights();
        }
        const uint32_t now_ms = SDL_GetTicks();
        const double dt = (touch_last_ms_ > 0 && now_ms > touch_last_ms_)
                              ? std::clamp(static_cast<double>(now_ms - touch_last_ms_) / 1000.0,
                                           0.004, 0.08)
                              : 0.016;
        touch_last_ms_ = now_ms;
        const double inst_v = (-dy) / dt;
        touch_vel_ema_ = (std::abs(touch_vel_ema_) < 1.0)
                             ? inst_v
                             : (0.40 * touch_vel_ema_ + 0.60 * inst_v);
        return true;
    }

    if (e.type == SDL_FINGERUP) {
        const int count = touch_tracker_.on_finger_up(e.tfinger.fingerId, win_w, win_h);
        if (touch_pinching_) {
            clear_pointer_highlights();
            touch_dragging_ = false;
            touch_vel_ema_ = 0.0;
            if (count == 0) {
                touch_pinching_ = false;
                touch_pinch_end_ms_ = SDL_GetTicks();
            }
            return true;
        }
        if (count == 0) {
            const bool was_drag = touch_dragging_;
            touch_dragging_ = false;
            if (was_drag) {
                clear_pointer_highlights();
                const uint32_t now_ms = SDL_GetTicks();
                const bool fresh = (touch_last_ms_ == 0 || (now_ms - touch_last_ms_) <= 140);
                if (fresh && touch_momentum_ > 0.05f && std::abs(touch_vel_ema_) > 60.0) {
                    scroll_vel_ = std::clamp(
                        touch_vel_ema_ * static_cast<double>(touch_momentum_) * 1.22,
                        -16000.0, 16000.0);
                    touch_coasting_ = true;
                }
                touch_vel_ema_ = 0.0;
                return true;
            }
            touch_vel_ema_ = 0.0;
        }
        return false;
    }

    if (e.type == SDL_MULTIGESTURE) {
        if (e.mgesture.numFingers >= 2) {
            touch_pinching_ = true;
            touch_dragging_ = false;
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
            touch_vel_ema_ = 0.0;
            clear_pointer_highlights();

            // Fallback for devices that emit SDL_MULTIGESTURE without individual SDL_FINGER* contacts
            if (touch_tracker_.active_count() < 2 && std::abs(e.mgesture.dDist) > 0.0005f) {
                tile_size_f_ = std::clamp(
                    tile_size_f_ * (1.0 + static_cast<double>(e.mgesture.dDist) * 3.8),
                    110.0, 400.0);
                int next_size = static_cast<int>(std::lround(tile_size_f_));
                if (next_size != tile_size_) {
                    const double anchor_y = std::clamp(
                        static_cast<double>(e.mgesture.y) * static_cast<double>(win_h) - viewport.y,
                        0.0, static_cast<double>(viewport.h));
                    set_tile_size(next_size, viewport.w, viewport.h, anchor_y);
                    if (callbacks_.on_tile_size_changed) callbacks_.on_tile_size_changed(tile_size_);
                }
            }
        }
        return true;
    }
    return false;
}

bool GalleryView::handle_pointer_motion_input(const SDL_Event& e, const Rect& viewport) {
    const uint32_t now_ms = SDL_GetTicks();
    const bool pinch_blocked =
        (touch_tracker_.active_count() >= 2 || touch_pinching_ ||
         (touch_pinch_end_ms_ != 0 && (now_ms - touch_pinch_end_ms_) < 160));
    const bool native_touch_owns_mouse =
        (touch_tracker_.active_count() > 0 || touch_dragging_ || touch_tracker_.seen_any_finger());
    if (e.type == SDL_MOUSEMOTION) {
        if (pinch_blocked ||
            (e.motion.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse)) {
            hovered_header_ = -1;
            hover_header_select_ = false;
            hovered_index_ = -1;
            hover_heart_ = false;
            cancel_marquee();
            mouse_drag_armed_ = false;
            mouse_dragging_ = false;
            return false;
        }
        if (marquee_armed_) {
            const int start_screen_y =
                viewport.y + static_cast<int>(std::lround(marquee_start_doc_y_ - scroll_y_));
            const int dx = e.motion.x - marquee_start_x_;
            const int dy = e.motion.y - start_screen_y;
            if (!marquee_active_ && (dx * dx + dy * dy) > 25) {
                marquee_active_ = true;
                clear_pointer_highlights();
                if (!selection_mode_ && callbacks_.on_ensure_select_mode) {
                    callbacks_.on_ensure_select_mode();
                }
                if (selected_.size() != items_.size()) {
                    selected_.assign(items_.size(), false);
                }
                marquee_base_selected_ = selected_;
                if (marquee_mode_ == MarqueeMode::Replace) {
                    stream_sel_policy_ = StreamSelectionPolicy::None;
                }
            }
            if (marquee_active_) {
                marquee_cur_x_ = e.motion.x;
                marquee_cur_y_ = e.motion.y;
                apply_marquee_selection(viewport);
                return true;
            }
        }
        if (mouse_drag_armed_) {
            if (!mouse_dragging_ && std::abs(e.motion.y - mouse_drag_start_y_) > 10) {
                mouse_dragging_ = true;
                clear_pointer_highlights();
                mouse_drag_last_y_ = e.motion.y;
                mouse_last_ms_ = SDL_GetTicks();
                mouse_vel_ema_ = 0.0;
                return true;
            }
            if (mouse_dragging_) {
                const double dy = static_cast<double>(e.motion.y - mouse_drag_last_y_);
                mouse_drag_last_y_ = e.motion.y;
                scroll_y_ -= dy;
                clamp_scroll(viewport);
                const uint32_t t_ms = SDL_GetTicks();
                const double dt = (mouse_last_ms_ > 0 && t_ms > mouse_last_ms_)
                                      ? std::clamp(static_cast<double>(t_ms - mouse_last_ms_) / 1000.0,
                                                   0.004, 0.08)
                                      : 0.016;
                mouse_last_ms_ = t_ms;
                const double inst_v = (-dy) / dt;
                mouse_vel_ema_ = (std::abs(mouse_vel_ema_) < 1.0)
                                     ? inst_v
                                     : (0.40 * mouse_vel_ema_ + 0.60 * inst_v);
                return true;
            }
        }
        bool hsel = false;
        hovered_header_ = hit_test_header(e.motion.x, e.motion.y, viewport, &hsel);
        hover_header_select_ = hsel;
        bool hh = false;
        hovered_index_ = (hovered_header_ >= 0)
                             ? -1
                             : hit_test_item(e.motion.x, e.motion.y, viewport, &hh);
        hover_heart_ = hh;
        return false;
    }
    return false;
}

bool GalleryView::handle_left_button_input(const SDL_Event& e, const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    const uint32_t now_ms = SDL_GetTicks();
    const bool pinch_blocked =
        (touch_tracker_.active_count() >= 2 || touch_pinching_ ||
         (touch_pinch_end_ms_ != 0 && (now_ms - touch_pinch_end_ms_) < 160));
    const bool native_touch_owns_mouse =
        (touch_tracker_.active_count() > 0 || touch_dragging_ || touch_tracker_.seen_any_finger());
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (pinch_blocked ||
            (e.button.which == SDL_TOUCH_MOUSEID &&
             (touch_tracker_.active_count() >= 2 || touch_dragging_))) {
            clear_pointer_highlights();
            cancel_marquee();
            mouse_drag_armed_ = false;
            mouse_dragging_ = false;
            return true;
        }
        bool hsel = false;
        int hdr = hit_test_header(e.button.x, e.button.y, viewport, &hsel);
        if (hdr >= 0) {
            pressed_header_ = hdr;
            pressed_header_select_ = hsel;
            return true;
        }
        if (viewport.contains(e.button.x, e.button.y) &&
            !(e.button.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse)) {
            if (file_manager_mode_) {
                marquee_armed_ = true;
                marquee_active_ = false;
                marquee_start_x_ = e.button.x;
                marquee_start_doc_y_ = static_cast<double>(e.button.y - viewport.y) + scroll_y_;
                marquee_cur_x_ = e.button.x;
                marquee_cur_y_ = e.button.y;
                const SDL_Keymod mods = SDL_GetModState();
                if (platform::is_ctrl_pressed()) {
                    marquee_mode_ = MarqueeMode::Toggle;
                } else if ((mods & KMOD_SHIFT) != 0) {
                    marquee_mode_ = MarqueeMode::Add;
                } else {
                    marquee_mode_ = MarqueeMode::Replace;
                }
                scroll_vel_ = 0.0;
                touch_coasting_ = false;
            } else {
                mouse_drag_armed_ = true;
                mouse_dragging_ = false;
                mouse_drag_start_y_ = e.button.y;
                mouse_drag_last_y_ = e.button.y;
                mouse_vel_ema_ = 0.0;
                mouse_last_ms_ = SDL_GetTicks();
                scroll_vel_ = 0.0;
                touch_coasting_ = false;
            }
        }
        bool hh = false;
        int idx = hit_test_item(e.button.x, e.button.y, viewport, &hh);
        if (idx >= 0) {
            pressed_index_ = idx;
            pressed_heart_ = hh;
            return true;
        }
        if (file_manager_mode_ && marquee_armed_) {
            return true;
        }
    }

    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
        const bool was_marquee = marquee_active_;
        const bool was_mouse_drag = mouse_dragging_;
        cancel_marquee();
        mouse_drag_armed_ = false;
        mouse_dragging_ = false;
        if (pinch_blocked) {
            clear_pointer_highlights();
            return true;
        }
        if (was_marquee) {
            clear_pointer_highlights();
            if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
            return true;
        }
        if (was_mouse_drag) {
            clear_pointer_highlights();
            const uint32_t t_ms = SDL_GetTicks();
            const bool fresh = (mouse_last_ms_ == 0 || (t_ms - mouse_last_ms_) <= 140);
            if (fresh && touch_momentum_ > 0.05f && std::abs(mouse_vel_ema_) > 60.0) {
                scroll_vel_ = std::clamp(
                    mouse_vel_ema_ * static_cast<double>(touch_momentum_) * 1.22,
                    -16000.0, 16000.0);
                touch_coasting_ = true;
            }
            mouse_vel_ema_ = 0.0;
            return true;
        }
        if (pressed_header_ >= 0) {
            bool hsel = false;
            int hdr = hit_test_header(e.button.x, e.button.y, viewport, &hsel);
            int was_hdr = pressed_header_;
            bool was_sel = pressed_header_select_;
            pressed_header_ = -1;
            pressed_header_select_ = false;
            if (hdr >= 0 && hdr == was_hdr &&
                static_cast<size_t>(hdr) < gl.sections.size()) {
                if (was_sel && hsel && selection_mode_) {
                    toggle_section_selection(static_cast<size_t>(hdr));
                } else {
                    toggle_section_collapsed(gl.sections[static_cast<size_t>(hdr)].header);
                    clamp_scroll(viewport);
                }
                return true;
            }
            return true;
        }
        bool hh = false;
        int idx = hit_test_item(e.button.x, e.button.y, viewport, &hh);
        int was_pressed = pressed_index_;
        bool was_heart = pressed_heart_;
        pressed_index_ = -1;
        pressed_heart_ = false;
        if (idx >= 0 && idx == was_pressed) {
            size_t ui = static_cast<size_t>(idx);
            const SDL_Keymod mods = SDL_GetModState();
            const bool shift_held = (mods & KMOD_SHIFT) != 0;
            const bool ctrl_held = platform::is_ctrl_pressed();
            const bool selectable_media = is_item_selectable(ui);
            if (selection_mode_) {
                const uint32_t click_ms = SDL_GetTicks();
                const bool is_double_click =
                    file_manager_mode_ && !shift_held && !ctrl_held &&
                    (e.button.clicks >= 2 ||
                     (last_fm_click_index_ == idx && last_fm_click_ms_ != 0 &&
                      (click_ms - last_fm_click_ms_) <= 420));
                if (is_double_click && callbacks_.on_activate) {
                    if (last_fm_click_index_ == idx && ui < selected_.size()) {
                        selected_[ui] = last_fm_click_prev_sel_;
                        if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
                    }
                    last_fm_click_index_ = -1;
                    last_fm_click_ms_ = 0;
                    callbacks_.on_activate(ui, items_[ui]);
                } else if (shift_held && last_selected_index_ >= 0) {
                    last_fm_click_index_ = -1;
                    select_range_to(ui);
                } else {
                    last_fm_click_index_ = idx;
                    last_fm_click_prev_sel_ = (ui < selected_.size()) ? selected_[ui] : false;
                    last_fm_click_ms_ = click_ms;
                    toggle_selection(ui);
                }
            } else if ((ctrl_held || shift_held) && selectable_media && callbacks_.on_quick_select) {
                callbacks_.on_quick_select(ui, shift_held);
            } else if (!file_manager_mode_ && was_heart && hh) {
                if (callbacks_.on_toggle_favorite) callbacks_.on_toggle_favorite(ui, items_[ui]);
            } else {
                if (callbacks_.on_activate) callbacks_.on_activate(ui, items_[ui]);
            }
            return true;
        }
    }
    return false;
}

bool GalleryView::handle_key_input(const SDL_Event& e, const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    if (marquee_active_ && e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
        if (marquee_base_selected_.size() == items_.size()) {
            selected_ = marquee_base_selected_;
            if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
        }
        cancel_marquee();
        return true;
    }

    if (e.type == SDL_KEYDOWN) {
        SDL_Keycode sym = e.key.keysym.sym;
        if ((e.key.keysym.mod & KMOD_NUM) == 0) {
            switch (sym) {
                case SDLK_KP_8: sym = SDLK_UP; break;
                case SDLK_KP_2: sym = SDLK_DOWN; break;
                case SDLK_KP_9: sym = SDLK_PAGEUP; break;
                case SDLK_KP_3: sym = SDLK_PAGEDOWN; break;
                case SDLK_KP_7: sym = SDLK_HOME; break;
                case SDLK_KP_1: sym = SDLK_END; break;
                default: break;
            }
        }
        switch (sym) {
            case SDLK_DOWN:
                scroll_vel_ += 1040.0;
                return true;
            case SDLK_UP:
                scroll_vel_ -= 1040.0;
                return true;
            case SDLK_PAGEDOWN:
            case SDLK_SPACE:
                scroll_y_ += viewport.h * 0.85;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            case SDLK_PAGEUP:
                scroll_y_ -= viewport.h * 0.85;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            case SDLK_HOME:
                scroll_y_ = 0.0;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            case SDLK_END:
                scroll_y_ = std::max(0.0, gl.content_h - viewport.h);
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            default:
                break;
        }
    }
    return false;
}

} // namespace kujira
