#include "app/App.hpp"
#include "app/EventEffect.hpp"
#include "core/FramePacer.hpp"
#include "core/I18n.hpp"
#include "core/NaturalSort.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "index/LibraryIndex.hpp"
#include "media/Exif.hpp"
#include "platform/Platform.hpp"
#include "ui/Theme.hpp"
#include "ui/VectorIcons.hpp"

#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace kujira {

namespace fs = std::filesystem;

void App::open_rename_dialog(const fs::path& target) {
    if (target.empty()) return;
    gallery_.close_context_menu();
    topbar_.close_dropdown();

    std::error_code ec;
    rename_is_dir_ = fs::is_directory(target, ec);
    rename_target_ = target;
    if (rename_is_dir_) {
        rename_stem_ = path_filename_utf8(target);
        rename_ext_.clear();
    } else {
        rename_stem_ = path_stem_utf8(target);
        rename_ext_ = path_to_utf8(target.extension());
        if (rename_stem_.empty()) {
            rename_stem_ = path_filename_utf8(target);
            rename_ext_.clear();
        }
    }
    rename_hover_btn_ = 0;
    rename_open_ = true;
    SDL_StartTextInput();
}

void App::close_rename_dialog() {
    rename_open_ = false;
    rename_hover_btn_ = 0;
    if (!filter_open_) {
        SDL_StopTextInput();
    }
}

void App::commit_rename_dialog() {
    if (!rename_open_) return;

    auto trim = [](std::string s) {
        size_t a = 0;
        while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
        size_t b = s.size();
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
        return s.substr(a, b - a);
    };
    const std::string stem = trim(rename_stem_);
    auto is_invalid_name = [](const std::string& s) {
        if (s.empty() || s == "." || s == "..") return true;
        for (unsigned char c : s) {
            if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' ||
                c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
                return true;
            }
        }
        return false;
    };
    if (is_invalid_name(stem)) {
        show_toast(tr("toast.rename_invalid"), 2.8);
        return;
    }

    const std::string new_name = stem + rename_ext_;
    const std::string old_name = path_filename_utf8(rename_target_);
    if (new_name == old_name) {
        close_rename_dialog();
        return;
    }

    const fs::path new_path = rename_target_.parent_path() / utf8_to_path(new_name);
    std::error_code ec;
    if (fs::exists(new_path, ec)) {
        std::error_code eq_ec;
        if (!fs::equivalent(rename_target_, new_path, eq_ec) || eq_ec) {
            show_toast(tr("toast.rename_exists"), 2.8);
            return;
        }
    }

    ec.clear();
    fs::rename(rename_target_, new_path, ec);
    if (ec) {
        show_toast(tr("toast.rename_failed"), 3.0);
        return;
    }

    if (favorites_.is_favorite(rename_target_)) {
        favorites_.remove(rename_target_);
        if (!favorites_.is_favorite(new_path)) favorites_.toggle(new_path);
        persist_favorites();
    }
    if (thumbs_) thumbs_->invalidate(MediaKey{rename_target_, {}});
    invalidate_scan_cache();
    monitor_.trigger_now();

    const double old_y = gallery_.scroll_y();
    close_rename_dialog();
    if (view_state_ == ViewState::Gallery) {
        reload_gallery(false, old_y);
    }
    show_toast(tr_fmt("toast.renamed", new_name), 2.8);
}

void App::process_event(const SDL_Event& e, EventEffect& effect) {
            effect.needs_redraw = true;
            if (handle_system_events(e, effect)) return;
            if (handle_rename_dialog_event(e, effect)) return;

            // Collapsible on-screen --frame-stats HUD box (click to minimize / expand)
            if (frame_stats_hud_.handle_event(e)) return;

            if (handle_global_click_event(e, effect)) return;
            if (handle_keyboard_event(e, effect)) return;

            // Firefox-style middle-click autoscroll: clicking anywhere or pressing Esc exits cleanly,
            // and moving the cursor anywhere (including over TopBar) steers autoscroll smoothly.
            const bool gallery_auto =
                ((view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) &&
                 gallery_.is_autoscrolling());
            const bool strip_auto =
                (view_state_ == ViewState::StripReader && strip_reader_.is_autoscrolling());
            if (gallery_auto || strip_auto) {
                if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_FINGERDOWN ||
                    (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE)) {
                    gallery_.cancel_autoscroll();
                    strip_reader_.cancel_autoscroll();
                    return;
                }
                if (e.type == SDL_MOUSEMOTION) {
                    if (gallery_auto) gallery_.handle_event(e, effect.content_vp);
                    if (strip_auto) strip_reader_.handle_event(e, effect.content_vp);
                    return;
                }
            }

            if (handle_pointer_drag_event(e, effect)) return;

            if (is_topbar_shown() && topbar_.handle_event(e)) {
                if (e.type == SDL_MOUSEBUTTONDOWN) {
                    if (view_state_ == ViewState::Lightbox) lightbox_.close_context_menu();
                    if (view_state_ == ViewState::Gallery) gallery_.close_context_menu();
                }
                return;
            }

            if (View* v = active_view()) {
                v->handle_event(e, effect.content_vp);
            }
}

bool App::handle_system_events(const SDL_Event& e, EventEffect& effect) {
            if (e.type == SDL_SYSWMEVENT) {
                platform::process_scroll_source_event(e);
                return false;
            }
            if (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_KEYDOWN) {
                slideshow_idle_sec_ = 0.0;
                if (slideshow_chrome_hidden_) {
                    slideshow_chrome_hidden_ = false;
                    set_cursor_visible(true);
                }
            }
            if (windowing_.fullscreen && e.type == SDL_MOUSEMOTION) {
                if (e.motion.y <= 14) {
                    windowing_.fs_topbar_visible = true;
                    fs_topbar_reveal_.clear();
                } else if (windowing_.fs_topbar_visible && e.motion.y <= topbar_.total_height() + 18) {
                    fs_topbar_reveal_.clear();
                }
            }
            if (e.type == SDL_DROPFILE) {
                if (e.drop.file) {
                    fs::path dropped = utf8_to_path(e.drop.file);
                    SDL_free(e.drop.file);
                    open_dropped_path(dropped);
                }
                return true;
            }
            if (e.type == SDL_QUIT) {
                running_ = false;
                return true;
            }
            if (e.type == SDL_WINDOWEVENT) {
                if (e.window.event == SDL_WINDOWEVENT_MAXIMIZED) {
                    windowing_.maximized = true;
                    settings_.window_maximized = true;
                    mark_settings_dirty();
                    topbar_.set_maximized(true);
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_RESTORED) {
                    windowing_.maximized = false;
                    settings_.window_maximized = false;
                    mark_settings_dirty();
                    topbar_.set_maximized(false);
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
                    e.window.event == SDL_WINDOWEVENT_LEAVE) {
                    topbar_.clear_hover();
                    if (windowing_.fullscreen && !is_topbar_pinned_in_fullscreen()) {
                        windowing_.fs_topbar_visible = false;
                        fs_topbar_reveal_.clear();
                    }
                    if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                        gallery_.cancel_autoscroll();
                        strip_reader_.cancel_autoscroll();
                        if (windowing_.dragging) SDL_CaptureMouse(SDL_FALSE);
                        windowing_.drag_pending = false;
                        windowing_.dragging = false;
                    }
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_MOVED ||
                    e.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED) {
                    timing_.target_dt = display_target_dt();
                    timing_.vsync_dt = timing_.target_dt;
                    timing_.pacer.set_base_dt(timing_.target_dt);
                    timing_.pacer.reset();
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    timing_.target_dt = display_target_dt();
                    timing_.vsync_dt = timing_.target_dt;
                    timing_.pacer.set_base_dt(timing_.target_dt);
                    if (!windowing_.fullscreen && !windowing_.maximized) {
                        normal_win_w_ = e.window.data1;
                        normal_win_h_ = e.window.data2;
                        settings_.window_width = e.window.data1;
                        settings_.window_height = e.window.data2;
                    }
                    topbar_.layout(e.window.data1, fonts_);
                    int tbh = windowing_.fullscreen ? 0 : topbar_.total_height();
                    effect.content_vp = Rect{0, tbh, e.window.data1,
                                      std::max(1, e.window.data2 - tbh)};
                    return true;
                }
            }
    return false;
}

bool App::handle_rename_dialog_event(const SDL_Event& e, EventEffect& effect) {
            // Inline Rename modal intercepts all keyboard/text/mouse input while open
            if (rename_open_) {
                if (e.type == SDL_TEXTINPUT) {
                    for (const char* p = e.text.text; *p != '\0'; ++p) {
                        unsigned char c = static_cast<unsigned char>(*p);
                        if (c >= 0x20 && c != '/' && c != '\\' && c != ':' && c != '*' &&
                            c != '?' && c != '"' && c != '<' && c != '>' && c != '|') {
                            rename_stem_.push_back(*p);
                        }
                    }
                    return true;
                }
                if (e.type == SDL_KEYDOWN) {
                    if (e.key.keysym.sym == SDLK_ESCAPE) {
                        close_rename_dialog();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER) {
                        commit_rename_dialog();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_BACKSPACE) {
                        if (!rename_stem_.empty()) {
                            while (!rename_stem_.empty() &&
                                   (static_cast<unsigned char>(rename_stem_.back()) & 0xC0) == 0x80) {
                                rename_stem_.pop_back();
                            }
                            if (!rename_stem_.empty()) rename_stem_.pop_back();
                        }
                        return true;
                    }
                    return true;
                }
                if (e.type == SDL_MOUSEMOTION) {
                    if (rename_ok_rect_.contains(e.motion.x, e.motion.y)) {
                        rename_hover_btn_ = 2;
                    } else if (rename_cancel_rect_.contains(e.motion.x, e.motion.y)) {
                        rename_hover_btn_ = 1;
                    } else {
                        rename_hover_btn_ = 0;
                    }
                    return true;
                }
                if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                    if (rename_ok_rect_.contains(e.button.x, e.button.y)) {
                        commit_rename_dialog();
                    } else if (rename_cancel_rect_.contains(e.button.x, e.button.y) ||
                               !rename_modal_rect_.contains(e.button.x, e.button.y)) {
                        close_rename_dialog();
                    }
                    return true;
                }
                if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
                    e.type == SDL_MOUSEWHEEL) {
                    return true;
                }
            }
    return false;
}

bool App::handle_global_click_event(const SDL_Event& e, EventEffect& effect) {
            // Mouse side buttons (X1 = Back / Prev, X2 = Next in Lightbox)
            if (e.type == SDL_MOUSEBUTTONDOWN) {
                if (e.button.button == SDL_BUTTON_X1) {
                    if (view_state_ == ViewState::Lightbox) {
                        lightbox_.prev_image();
                    } else if (view_state_ == ViewState::StripReader ||
                               view_state_ == ViewState::Import ||
                               gallery_select_mode_ || !nav_.nav_stack_.empty()) {
                        navigate_back();
                    }
                    return true;
                }
                if (e.button.button == SDL_BUTTON_X2) {
                    if (view_state_ == ViewState::Lightbox) {
                        lightbox_.next_image();
                    }
                    return true;
                }
            }

            // Route keyboard input to folder right-click context menu (numeric scan depth 0..10)
            if (is_topbar_shown() && topbar_.has_root_context_menu() &&
                (e.type == SDL_KEYDOWN || e.type == SDL_TEXTINPUT)) {
                if (topbar_.handle_event(e)) return true;
            }
    return false;
}

bool App::handle_keyboard_event(const SDL_Event& e, EventEffect& effect) {
            if (e.type == SDL_TEXTINPUT && view_state_ == ViewState::Gallery && filter_open_) {
                if (e.text.text[0] != '\0') {
                    filter_query_.append(e.text.text);
                    apply_gallery_filter(true);
                }
                return true;
            }
            if (e.type == SDL_KEYDOWN) {
                const bool ctrl = (e.key.keysym.mod & KMOD_CTRL) != 0;
                if (handle_filter_bar_keys(e, ctrl)) return true;
                if (e.key.keysym.sym == SDLK_f || e.key.keysym.sym == SDLK_F11) {
                    toggle_fullscreen();
                    return true;
                }
                if (handle_strip_reader_keys(e, ctrl)) return true;
                if (e.key.keysym.sym == SDLK_t && ctrl) {
                    settings_.theme = (settings_.theme == ThemeMode::DarkOcean)
                                          ? ThemeMode::LightSeaMist
                                          : ThemeMode::DarkOcean;
                    topbar_.set_theme_mode(settings_.theme);
                    persist_settings();
                    return true;
                }
                if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_BACKSPACE) {
                    if (view_state_ == ViewState::Gallery && gallery_.has_context_menu() &&
                        e.key.keysym.sym == SDLK_ESCAPE) {
                        gallery_.close_context_menu();
                    } else if (view_state_ == ViewState::Lightbox && lightbox_.has_context_menu() &&
                               e.key.keysym.sym == SDLK_ESCAPE) {
                        lightbox_.close_context_menu();
                    } else if (topbar_.dropdown_open()) {
                        topbar_.close_dropdown();
                    } else if (view_state_ != ViewState::Gallery || gallery_select_mode_ ||
                               !nav_.nav_stack_.empty()) {
                        navigate_back();
                    } else if (windowing_.fullscreen) {
                        toggle_fullscreen();
                    }
                    return true;
                }
                if (handle_gallery_keys(e, ctrl)) return true;
                if (handle_lightbox_keys(e, ctrl)) return true;
            }
    return false;
}

bool App::handle_filter_bar_keys(const SDL_Event& e, bool ctrl) {
                if (view_state_ == ViewState::Gallery && ctrl && e.key.keysym.sym == SDLK_f) {
                    toggle_filter_bar(!filter_open_);
                    return true;
                }
                if (view_state_ == ViewState::Gallery && filter_open_) {
                    if (e.key.keysym.sym == SDLK_ESCAPE) {
                        toggle_filter_bar(false);
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_BACKSPACE) {
                        if (!filter_query_.empty()) {
                            // Erase full UTF-8 codepoint cleanly
                            while (!filter_query_.empty() &&
                                   (static_cast<unsigned char>(filter_query_.back()) & 0xC0) == 0x80) {
                                filter_query_.pop_back();
                            }
                            if (!filter_query_.empty()) filter_query_.pop_back();
                            apply_gallery_filter(true);
                        }
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER) {
                        return true;
                    }
                    // Consume unmodified letter keys while typing in filter bar (so F/S don't trigger shortcuts)
                    if (!ctrl && e.key.keysym.sym >= SDLK_SPACE && e.key.keysym.sym <= SDLK_z) {
                        return true;
                    }
                }
    return false;
}

bool App::handle_strip_reader_keys(const SDL_Event& e, bool ctrl) {
                if (view_state_ == ViewState::StripReader && !ctrl) {
                    if (e.key.keysym.sym == SDLK_LEFTBRACKET) {
                        open_sibling_chapter(-1);
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_RIGHTBRACKET) {
                        open_sibling_chapter(1);
                        return true;
                    }
                }
    return false;
}

bool App::handle_gallery_keys(const SDL_Event& e, bool ctrl) {
    if (gallery_.handle_context_menu_key(e)) return true;
                if (view_state_ == ViewState::Gallery && ctrl && e.key.keysym.sym == SDLK_a &&
                    gallery_select_mode_) {
                    gallery_.select_all();
                    sync_topbar();
                    return true;
                }
                if (view_state_ == ViewState::Gallery && !filter_open_ &&
                    e.key.keysym.sym == SDLK_F2) {
                    int target_idx = -1;
                    const auto& items = gallery_.items();
                    if (gallery_select_mode_ && gallery_.selected_count() == 1) {
                        const auto& flags = gallery_.selected_flags();
                        for (size_t i = 0; i < items.size() && i < flags.size(); ++i) {
                            if (flags[i]) {
                                target_idx = static_cast<int>(i);
                                break;
                            }
                        }
                    } else if (gallery_.hovered_index() >= 0 &&
                               gallery_.hovered_index() < static_cast<int>(items.size())) {
                        target_idx = gallery_.hovered_index();
                    }
                    if (target_idx >= 0) {
                        const auto& it = items[static_cast<size_t>(target_idx)];
                        const bool arch_member =
                            (!it.previews.empty() && it.previews[0].is_archive_member());
                        if (!arch_member) {
                            open_rename_dialog(it.path);
                        }
                    }
                    return true;
                }
                if (view_state_ == ViewState::Gallery && !filter_open_ &&
                    e.key.keysym.sym == SDLK_DELETE) {
                    if (gallery_select_mode_ && gallery_.selected_count() > 0) {
                        batch_trash_selected();
                    } else {
                        int hidx = gallery_.hovered_index();
                        const auto& items = gallery_.items();
                        if (hidx >= 0 && hidx < static_cast<int>(items.size())) {
                            const auto& it = items[static_cast<size_t>(hidx)];
                            const bool arch_member =
                                (!it.previews.empty() && it.previews[0].is_archive_member());
                            if (is_media_kind(it.kind) && !arch_member) {
                                std::string fname = path_filename_utf8(it.path);
                                if (platform::move_to_trash(it.path)) {
                                    favorites_.remove(it.path);
                                    persist_favorites();
                                    if (thumbs_ && !it.previews.empty()) {
                                        thumbs_->invalidate(it.previews[0]);
                                    }
                                    monitor_.trigger_now();
                                    invalidate_scan_cache();
                                    reload_gallery(false, gallery_.scroll_y());
                                    show_toast(tr_fmt("toast.trash_moved", fname), 3.0);
                                } else {
                                    show_toast(tr("toast.trash_failed"), 3.0);
                                }
                            }
                        }
                    }
                    return true;
                }
                if (view_state_ == ViewState::Gallery && e.key.keysym.sym == SDLK_s && !ctrl) {
                    start_slideshow_from_gallery();
                    return true;
                }
    return false;
}

bool App::handle_lightbox_keys(const SDL_Event& e, bool ctrl) {
    if (lightbox_.handle_context_menu_key(e)) return true;
                if (view_state_ == ViewState::Lightbox) {
                    if (e.key.keysym.sym == SDLK_e && !ctrl) {
                        bool next = !lightbox_.edit_mode();
                        lightbox_.set_edit_mode(next);
                        topbar_.set_edit_open(next);
                        topbar_.sync_edit_params(lightbox_.edit_params());
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_r && !ctrl) {
                        lightbox_.rotate_cw();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_i && !ctrl) {
                        lightbox_.toggle_info();
                        topbar_.set_info_active(lightbox_.info_open());
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_s && !ctrl && !lightbox_.edit_mode()) {
                        bool next = !lightbox_.slideshow_active();
                        lightbox_.set_slideshow(next, static_cast<double>(settings_.slideshow_interval_sec));
                        sync_topbar();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_h && !ctrl) {
                        if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                            bool fav = favorites_.toggle(mk->file_path);
                            persist_favorites();
                            topbar_.set_favorite_active(fav);
                            lightbox_.set_favorite_active(fav);
                            show_toast(fav ? tr("toast.fav_added") : tr("toast.fav_removed"), 1.8);
                        }
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_DELETE && !lightbox_.edit_mode()) {
                        trash_current_lightbox_image();
                        return true;
                    }
                    if (ctrl && e.key.keysym.sym == SDLK_c) {
                        if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                            bool ok = platform::copy_image_to_clipboard(mk->file_path);
                            show_toast(ok ? tr("toast.clipboard_copied")
                                          : tr("toast.clipboard_unavailable"));
                        }
                        return true;
                    }
                    if (ctrl && e.key.keysym.sym == SDLK_p) {
                        if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                            platform::print_image(mk->file_path);
                            show_toast(tr("toast.sent_print"));
                        }
                        return true;
                    }
                }
    return false;
}

bool App::handle_pointer_drag_event(const SDL_Event& e, EventEffect& effect) {
            // In-app TopBar window drag & double-click maximize/restore (X11 + Windows/Wine)
            if (windowing_.manual_drag && !windowing_.fullscreen && is_topbar_shown()) {
                if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT &&
                    topbar_.is_draggable_point(e.button.x, e.button.y)) {
                    const uint32_t now_ms = SDL_GetTicks();
                    int gx = 0, gy = 0;
                    SDL_GetGlobalMouseState(&gx, &gy);
                    const bool is_dbl =
                        (topbar_last_click_ms_ != 0 &&
                         (now_ms - topbar_last_click_ms_) <= 450 &&
                         std::abs(gx - topbar_last_click_gx_) <= 6 &&
                         std::abs(gy - topbar_last_click_gy_) <= 6);
                    if (is_dbl) {
                        topbar_last_click_ms_ = 0; // Reset immediately so next double-click in same spot works!
                        if (windowing_.dragging) SDL_CaptureMouse(SDL_FALSE);
                        windowing_.drag_pending = false;
                        windowing_.dragging = false;
                        toggle_maximize();
                        return true;
                    }
                    topbar_last_click_ms_ = now_ms;
                    topbar_last_click_gx_ = gx;
                    topbar_last_click_gy_ = gy;

                    // When maximized, single clicks never unmaximize or drag — always require double-click!
                    if (windowing_.maximized) {
                        return true;
                    }
                    windowing_.drag_pending = true;
                    windowing_.dragging = false;
                    win_drag_start_gx_ = gx;
                    win_drag_start_gy_ = gy;
                    SDL_GetWindowPosition(window_, &win_drag_orig_x_, &win_drag_orig_y_);
                    return true;
                }
                if (e.type == SDL_MOUSEMOTION && (windowing_.drag_pending || windowing_.dragging)) {
                    int gx = 0, gy = 0;
                    SDL_GetGlobalMouseState(&gx, &gy);
                    int dx = gx - win_drag_start_gx_;
                    int dy = gy - win_drag_start_gy_;
                    if (!windowing_.dragging && (std::abs(dx) > 4 || std::abs(dy) > 4)) {
                        windowing_.dragging = true;
                        topbar_last_click_ms_ = 0; // Drag cancels pending double-click
                        SDL_CaptureMouse(SDL_TRUE);
                    }
                    if (windowing_.dragging) {
                        SDL_SetWindowPosition(window_, win_drag_orig_x_ + dx, win_drag_orig_y_ + dy);
                        return true;
                    }
                }
                if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT &&
                    (windowing_.drag_pending || windowing_.dragging)) {
                    if (windowing_.dragging) SDL_CaptureMouse(SDL_FALSE);
                    windowing_.drag_pending = false;
                    windowing_.dragging = false;
                    return true;
                }
            }
    return false;
}

} // namespace kujira
