#include "views/LightboxView.hpp"
#include "core/I18n.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "index/ZipArchive.hpp"
#include "media/ThumbCache.hpp"
#include "ui/FontManager.hpp"
#include "ui/MenuModel.hpp"
#include "ui/MouseState.hpp"
#include "ui/Theme.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace kujira {

void LightboxView::open_context_menu(int mx, int my, const Rect& viewport) {
    const MediaKey* mk = current_media();
    if (!mk) {
        close_context_menu();
        return;
    }
    const bool is_archive = mk->is_archive_member();

    ctx_rows_.clear();
    auto add = [&](LightboxContextAction act, std::string label, IconKind icon,
                   bool danger = false, bool sep = false) {
        MenuItemRow row;
        row.action = static_cast<int>(act);
        row.label = std::move(label);
        row.icon = icon;
        row.danger = danger;
        row.separator_before = sep;
        ctx_rows_.push_back(std::move(row));
    };

    if (!is_archive) {
        add(LightboxContextAction::ToggleFavorite, tr("btn.favorite"),
            is_favorite_ ? IconKind::HeartFilled : IconKind::Heart);
    }
    add(LightboxContextAction::ToggleEdit, tr("btn.edit"), IconKind::Edit);
    add(LightboxContextAction::ToggleInfo, tr("btn.info"), IconKind::Info);
    add(LightboxContextAction::RotateCW, tr("btn.rot_cw"), IconKind::RotateCW);

    bool first_file_act = true;
    if (!is_archive) {
        add(LightboxContextAction::CopyImage, tr("menu.copy_image"), IconKind::None, false, first_file_act);
        first_file_act = false;
    }
    add(LightboxContextAction::SaveEmailCopy, tr("menu.save_email"), IconKind::Save, false, first_file_act);
    if (!is_archive) {
        add(LightboxContextAction::PrintImage, tr("menu.print_image"), IconKind::None);
        add(LightboxContextAction::SetWallpaper, tr("menu.set_wallpaper"), IconKind::None);
    }
    add(LightboxContextAction::RevealInFolder, tr("menu.open_folder"), IconKind::Folder);

    if (!is_archive) {
        add(LightboxContextAction::TrashImage, tr("menu.trash_image"), IconKind::Trash, true, true);
    }

    ctx_rect_ = ui::layout_menu(ctx_rows_, mx, my, 268, viewport);
    ctx_open_ = true;
    ctx_hover_ = -1;
    ctx_pressed_ = -1;
}

bool LightboxView::handle_event(const SDL_Event& e, const Rect& viewport) {
    const int bw = 44, bh = 72;
    prev_btn_rect_ = Rect{viewport.x + 16, viewport.y + (viewport.h - bh) / 2, bw, bh};
    next_btn_rect_ = Rect{viewport.x + viewport.w - bw - 16, viewport.y + (viewport.h - bh) / 2, bw, bh};

    if (handle_context_menu_input(e, viewport)) return true;
    if (handle_info_panel_input(e, viewport)) return true;
    if (handle_crop_input(e, viewport)) return true;
    if (handle_scroll_touch_input(e, viewport)) return true;
    if (handle_button_input(e, viewport)) return true;
    if (handle_key_input(e, viewport)) return true;
    return false;
}

void LightboxView::activate_context_row(int hit) {
    const int n = static_cast<int>(ctx_rows_.size());
    if (hit < 0 || hit >= n) {
        close_context_menu();
        return;
    }
    LightboxContextAction act =
        static_cast<LightboxContextAction>(ctx_rows_[static_cast<size_t>(hit)].action);
    close_context_menu();
    if (callbacks_.on_context_action) callbacks_.on_context_action(act);
}

bool LightboxView::handle_context_menu_key(const SDL_Event& e) {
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

bool LightboxView::handle_context_menu_input(const SDL_Event& e, const Rect& viewport) {
    // Right-click context menu interaction (captures clicks & hover while open)
    if (ctx_open_) {
        if (e.type == SDL_MOUSEMOTION) {
            ctx_hover_ = ui::menu_hit_index(ctx_rows_, e.motion.x, e.motion.y);
            hover_prev_ = false;
            hover_next_ = false;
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
            if (viewport.contains(e.button.x, e.button.y)) {
                open_context_menu(e.button.x, e.button.y, viewport);
                return true;
            }
            close_context_menu();
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_MIDDLE) {
            close_context_menu();
            return true;
        }
        if (e.type == SDL_MOUSEWHEEL || e.type == SDL_FINGERDOWN) {
            close_context_menu();
        }
    }

    // Open context menu on right-click anywhere inside the single-image viewport
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT) {
        if (viewport.contains(e.button.x, e.button.y) &&
            active_crop_handle_ == CropHandle::None && current_media() != nullptr) {
            panning_ = false;
            open_context_menu(e.button.x, e.button.y, viewport);
            return true;
        }
    }
    return false;
}

bool LightboxView::handle_info_panel_input(const SDL_Event& e, const Rect& viewport) {
    // Photo Info popover "Open Folder" button click
    if (info_open_) {
        if (e.type == SDL_MOUSEMOTION) {
            hover_info_reveal_ = info_reveal_rect_.contains(e.motion.x, e.motion.y);
        } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            if (info_reveal_rect_.contains(e.button.x, e.button.y)) {
                if (const MediaKey* mk = current_media(); mk && callbacks_.on_reveal_folder) {
                    callbacks_.on_reveal_folder(mk->file_path);
                }
                return true;
            }
        }
    }
    return false;
}

bool LightboxView::handle_crop_input(const SDL_Event& e, const Rect& viewport) {
    Rect img_rect = compute_image_screen_rect(viewport);

    if (crop_mode_) {
        if (e.type == SDL_MOUSEMOTION) {
            hover_crop_handle_ = hit_test_crop(e.motion.x, e.motion.y, img_rect);
            if (active_crop_handle_ != CropHandle::None && img_rect.w > 1 && img_rect.h > 1) {
                float dx = static_cast<float>(e.motion.x - crop_drag_start_x_) / static_cast<float>(img_rect.w);
                float dy = static_cast<float>(e.motion.y - crop_drag_start_y_) / static_cast<float>(img_rect.h);
                constexpr float kMinSpan = 0.05f;

                if (active_crop_handle_ == CropHandle::Move) {
                    float w = crop_start_x1_ - crop_start_x0_;
                    float h = crop_start_y1_ - crop_start_y0_;
                    float nx0 = std::clamp(crop_start_x0_ + dx, 0.0f, 1.0f - w);
                    float ny0 = std::clamp(crop_start_y0_ + dy, 0.0f, 1.0f - h);
                    edit_params_.crop_x0 = nx0;
                    edit_params_.crop_y0 = ny0;
                    edit_params_.crop_x1 = nx0 + w;
                    edit_params_.crop_y1 = ny0 + h;
                } else {
                    if (active_crop_handle_ == CropHandle::TopLeft ||
                        active_crop_handle_ == CropHandle::BottomLeft) {
                        edit_params_.crop_x0 = std::clamp(crop_start_x0_ + dx, 0.0f,
                                                          edit_params_.crop_x1 - kMinSpan);
                    }
                    if (active_crop_handle_ == CropHandle::TopRight ||
                        active_crop_handle_ == CropHandle::BottomRight) {
                        edit_params_.crop_x1 = std::clamp(crop_start_x1_ + dx,
                                                          edit_params_.crop_x0 + kMinSpan, 1.0f);
                    }
                    if (active_crop_handle_ == CropHandle::TopLeft ||
                        active_crop_handle_ == CropHandle::TopRight) {
                        edit_params_.crop_y0 = std::clamp(crop_start_y0_ + dy, 0.0f,
                                                          edit_params_.crop_y1 - kMinSpan);
                    }
                    if (active_crop_handle_ == CropHandle::BottomLeft ||
                        active_crop_handle_ == CropHandle::BottomRight) {
                        edit_params_.crop_y1 = std::clamp(crop_start_y1_ + dy,
                                                          edit_params_.crop_y0 + kMinSpan, 1.0f);
                    }
                    enforce_crop_aspect(active_crop_handle_);
                }
                return true;
            }
            return false;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            CropHandle h = hit_test_crop(e.button.x, e.button.y, img_rect);
            if (h != CropHandle::None) {
                active_crop_handle_ = h;
                crop_drag_start_x_ = e.button.x;
                crop_drag_start_y_ = e.button.y;
                crop_start_x0_ = edit_params_.crop_x0;
                crop_start_y0_ = edit_params_.crop_y0;
                crop_start_x1_ = edit_params_.crop_x1;
                crop_start_y1_ = edit_params_.crop_y1;
                return true;
            }
        }
        if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
            if (active_crop_handle_ != CropHandle::None) {
                active_crop_handle_ = CropHandle::None;
                history_.push(edit_params_);
                return true;
            }
        }
    }
    return false;
}

bool LightboxView::handle_scroll_touch_input(const SDL_Event& e, const Rect& viewport) {
    const int win_w = viewport.x + viewport.w;
    const int win_h = viewport.y + viewport.h;
    const bool native_touch_owns_mouse =
        (touch_tracker_.active_count() > 0 || touch_tracker_.seen_any_finger());

    if (e.type == SDL_MOUSEMOTION) {
        hover_prev_ = !crop_mode_ && (index_ > 0) && prev_btn_rect_.contains(e.motion.x, e.motion.y);
        hover_next_ = !crop_mode_ && (index_ + 1 < images_.size()) &&
                      next_btn_rect_.contains(e.motion.x, e.motion.y);
        if (panning_ && !(e.motion.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse)) {
            pan_x_ += (e.motion.x - pan_last_x_);
            pan_y_ += (e.motion.y - pan_last_y_);
            pan_last_x_ = e.motion.x;
            pan_last_y_ = e.motion.y;
            return true;
        }
        return false;
    }

    if (e.type == SDL_MOUSEWHEEL && !crop_mode_) {
        const double raw_wy = (e.wheel.preciseY != 0.0f)
                                  ? static_cast<double>(e.wheel.preciseY)
                                  : static_cast<double>(e.wheel.y);
        if (std::abs(raw_wy) > 1e-6) {
            const MouseState mouse = mouse_state();
            const double wy = reverse_zoom_ ? -raw_wy : raw_wy;
            const double factor = std::pow(1.18, wy);
            zoom_at(zoom_ * factor, mouse.x, mouse.y, viewport);
        }
        return true;
    }

    if (e.type == SDL_FINGERDOWN && !crop_mode_) {
        const int count = touch_tracker_.on_finger_down(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, win_w, win_h);
        if (count >= 2) {
            panning_ = false;
            touch_swipe_active_ = false;
            return true;
        }
        touch_swipe_active_ = (zoom_ <= 1.02);
        touch_swipe_dx_ = 0.0;
        touch_swipe_dy_ = 0.0;
        touch_swipe_start_ms_ = SDL_GetTicks();
        return false;
    }

    if (e.type == SDL_FINGERMOTION && !crop_mode_) {
        double dx_norm = 0.0, dy_norm = 0.0, scale = 1.0, cx_px = 0.0, cy_px = 0.0;
        const bool got_pinch = touch_tracker_.on_finger_motion(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, e.tfinger.dx, e.tfinger.dy,
            win_w, win_h, dx_norm, dy_norm, scale, cx_px, cy_px);
        if (touch_tracker_.active_count() >= 2) {
            panning_ = false;
            touch_swipe_active_ = false;
            if (got_pinch) {
                int anchor_x = std::clamp(static_cast<int>(std::lround(cx_px)),
                                          viewport.x, viewport.x + viewport.w);
                int anchor_y = std::clamp(static_cast<int>(std::lround(cy_px)),
                                          viewport.y, viewport.y + viewport.h);
                zoom_at(zoom_ * scale, anchor_x, anchor_y, viewport);
            }
            return true;
        }
        if (zoom_ > 1.02 && !panning_) {
            touch_swipe_active_ = false;
            const double dx_px = dx_norm * static_cast<double>(win_w);
            const double dy_px = dy_norm * static_cast<double>(win_h);
            pan_x_ += dx_px;
            pan_y_ += dy_px;
            if (std::hypot(dx_px, dy_px) > 2.0) {
                has_last_click_ = false;
            }
            return true;
        }
        if (touch_swipe_active_ && zoom_ <= 1.02) {
            const double dx_px = dx_norm * static_cast<double>(win_w);
            const double dy_px = dy_norm * static_cast<double>(win_h);
            touch_swipe_dx_ += dx_px;
            touch_swipe_dy_ += dy_px;
            if (std::hypot(touch_swipe_dx_, touch_swipe_dy_) > 10.0) {
                has_last_click_ = false;
            }
            return true;
        }
    }

    if (e.type == SDL_FINGERUP && !crop_mode_) {
        const int count = touch_tracker_.on_finger_up(e.tfinger.fingerId, win_w, win_h);
        if (count == 0 && touch_swipe_active_) {
            touch_swipe_active_ = false;
            const uint32_t elapsed_ms = SDL_GetTicks() - touch_swipe_start_ms_;
            if (zoom_ <= 1.02 && elapsed_ms <= 700 &&
                std::abs(touch_swipe_dx_) >= 60.0 &&
                std::abs(touch_swipe_dx_) > std::abs(touch_swipe_dy_) * 1.35) {
                if (touch_swipe_dx_ < 0.0) {
                    next_image(false);
                } else {
                    prev_image();
                }
                return true;
            }
        }
        return false;
    }

    if (e.type == SDL_MULTIGESTURE && !crop_mode_) {
        // Fallback for devices that emit SDL_MULTIGESTURE without individual SDL_FINGER* contacts
        if (touch_tracker_.active_count() < 2 &&
            e.mgesture.numFingers >= 2 && std::abs(e.mgesture.dDist) > 0.0005f) {
            int anchor_x = std::clamp(static_cast<int>(std::lround(e.mgesture.x * win_w)),
                                      viewport.x, viewport.x + viewport.w);
            int anchor_y = std::clamp(static_cast<int>(std::lround(e.mgesture.y * win_h)),
                                      viewport.y, viewport.y + viewport.h);
            double next_zoom = zoom_ + static_cast<double>(e.mgesture.dDist) * zoom_ * 4.5;
            zoom_at(next_zoom, anchor_x, anchor_y, viewport);
        }
        return true;
    }
    return false;
}

bool LightboxView::handle_button_input(const SDL_Event& e, const Rect& viewport) {
    const bool native_touch_owns_mouse =
        (touch_tracker_.active_count() > 0 || touch_tracker_.seen_any_finger());
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (touch_tracker_.active_count() >= 2) return true;
        if (!viewport.contains(e.button.x, e.button.y)) return false;

        if (!crop_mode_ && index_ > 0 && prev_btn_rect_.contains(e.button.x, e.button.y)) {
            prev_image();
            return true;
        }
        if (!crop_mode_ && index_ + 1 < images_.size() &&
            next_btn_rect_.contains(e.button.x, e.button.y)) {
            next_image(false);
            return true;
        }
        if (!crop_mode_) {
            uint32_t now_ms = SDL_GetTicks();
            const bool is_touch_tap = (e.button.which == SDL_TOUCH_MOUSEID);
            const uint32_t tol_ms = is_touch_tap ? 420 : 360;
            const int tol_px = is_touch_tap ? 40 : 10;
            bool is_double = has_last_click_ &&
                             (now_ms - last_click_ticks_ <= tol_ms) &&
                             (std::abs(e.button.x - last_click_x_) <= tol_px) &&
                             (std::abs(e.button.y - last_click_y_) <= tol_px);
            if (is_double) {
                // Consume the double-click so a 3rd click does NOT immediately zoom again!
                has_last_click_ = false;
                if (zoom_ > 1.05) {
                    reset_zoom();
                } else {
                    zoom_at(2.2, e.button.x, e.button.y, viewport);
                }
                return true;
            }
            has_last_click_ = true;
            last_click_ticks_ = now_ms;
            last_click_x_ = e.button.x;
            last_click_y_ = e.button.y;
        }
        if (!crop_mode_ && zoom_ > 1.02 &&
            !(e.button.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse)) {
            panning_ = true;
            pan_last_x_ = e.button.x;
            pan_last_y_ = e.button.y;
            return true;
        }
    }

    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
        if (panning_) {
            panning_ = false;
            return true;
        }
    }
    return false;
}

bool LightboxView::handle_key_input(const SDL_Event& e, const Rect& viewport) {
    if (e.type == SDL_KEYUP) {
        if (e.key.keysym.sym == SDLK_SPACE && edit_mode_ && compare_original_) {
            compare_original_ = false;
            return true;
        }
    }

    if (e.type == SDL_KEYDOWN) {
        if ((e.key.keysym.mod & KMOD_CTRL) != 0 && edit_mode_) {
            if (e.key.keysym.sym == SDLK_z) {
                return undo_edit();
            }
            if (e.key.keysym.sym == SDLK_y) {
                return redo_edit();
            }
        }

        SDL_Keycode sym = e.key.keysym.sym;
        if ((e.key.keysym.mod & KMOD_NUM) == 0) {
            switch (sym) {
                case SDLK_KP_4: sym = SDLK_LEFT; break;
                case SDLK_KP_6: sym = SDLK_RIGHT; break;
                case SDLK_KP_9: sym = SDLK_PAGEUP; break;
                case SDLK_KP_3: sym = SDLK_PAGEDOWN; break;
                case SDLK_KP_7: sym = SDLK_HOME; break;
                case SDLK_KP_1: sym = SDLK_END; break;
                default: break;
            }
        }

        switch (sym) {
            case SDLK_SPACE:
                if (edit_mode_ && !crop_mode_) {
                    compare_original_ = true;
                    return true;
                }
                if (slideshow_active_) {
                    slideshow_paused_ = !slideshow_paused_;
                    if (!slideshow_paused_) {
                        slideshow_slide_start_ = std::chrono::steady_clock::now();
                        slideshow_timer_armed_ = (display_texture_ != nullptr);
                    }
                    if (callbacks_.on_changed) callbacks_.on_changed();
                    return true;
                }
                if (!crop_mode_) {
                    next_image(false);
                    return true;
                }
                break;
            case SDLK_RIGHT:
            case SDLK_PAGEDOWN:
                if (!crop_mode_) {
                    next_image(slideshow_active_);
                    return true;
                }
                break;
            case SDLK_LEFT:
            case SDLK_PAGEUP:
                if (!crop_mode_) {
                    prev_image();
                    return true;
                }
                break;
            case SDLK_HOME:
                if (!crop_mode_ && !images_.empty() && index_ != 0) {
                    index_ = 0;
                    reset_zoom();
                    edit_params_.reset();
                    history_.reset(edit_params_);
                    compare_original_ = false;
                    slideshow_timer_armed_ = false;
                    reset_current_exif();
                    start_async_load(false);
                    if (callbacks_.on_changed) callbacks_.on_changed();
                    return true;
                }
                break;
            case SDLK_END:
                if (!crop_mode_ && !images_.empty() && index_ + 1 < images_.size()) {
                    index_ = images_.size() - 1;
                    reset_zoom();
                    edit_params_.reset();
                    history_.reset(edit_params_);
                    compare_original_ = false;
                    slideshow_timer_armed_ = false;
                    reset_current_exif();
                    start_async_load(false);
                    if (callbacks_.on_changed) callbacks_.on_changed();
                    return true;
                }
                break;
            case SDLK_0:
                reset_zoom();
                return true;
            case SDLK_EQUALS:
            case SDLK_PLUS:
                if (!crop_mode_) {
                    zoom_ = std::clamp(zoom_ * 1.2, 0.5, 8.0);
                    return true;
                }
                break;
            case SDLK_MINUS:
                if (!crop_mode_) {
                    zoom_ = std::clamp(zoom_ / 1.2, 0.5, 8.0);
                    return true;
                }
                break;
            default:
                break;
        }
    }
    return false;
}


bool LightboxView::wants_hand_cursor() const noexcept {
    if (ctx_open_) return ctx_hover_ >= 0;
    return hover_prev_ || hover_next_ || hover_info_reveal_ ||
           hover_crop_handle_ != CropHandle::None ||
           active_crop_handle_ != CropHandle::None || panning_;
}


} // namespace kujira
