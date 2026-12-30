#include "ui/TopBar.hpp"
#include "ui/TopBarInternal.hpp"
#include "core/I18n.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "ui/FontManager.hpp"
#include "ui/MenuModel.hpp"
#include "ui/Theme.hpp"

#include <algorithm>

namespace kujira {

namespace {

bool dispatch_with_slider_commit(WidgetGroup& group, const SDL_Event& e,
                                 bool was_dragging,
                                 const std::function<void()>& on_commit) {
    if (!group.handle_event(e)) return false;
    if (was_dragging && e.type == SDL_MOUSEBUTTONUP && on_commit) {
        on_commit();
    }
    return true;
}

} // namespace

bool TopBar::handle_event(const SDL_Event& e) {
    if (e.type == SDL_MOUSEMOTION) {
        Rect hit{whale_rect_.x - 4, whale_rect_.y - 4, whale_rect_.w + 8, whale_rect_.h + 8};
        whale_hovered_ = (!dropdown_open() && hit.contains(e.motion.x, e.motion.y));
    }

    if (handle_root_dropdown(e)) return true;
    if (handle_hamburger_menu(e)) return true;
    if (handle_import_opts(e)) return true;
    if (handle_edit_more_popover(e)) return true;
    // 5. Regular TopBar & Edit Sub-Bar Widgets
    bool was_dragging_basic = slider_brightness_.dragging() || slider_contrast_.dragging() ||
                              slider_saturation_.dragging() || slider_warmth_.dragging();

    if (dispatch_with_slider_commit(bar_event_widgets_, e, was_dragging_basic,
                                    cb_.on_edit_commit_history)) {
        return true;
    }

    // Consume mouse-DOWN inside non-draggable top bar chrome (edit/filter strips, etc.),
    // while leaving empty main-bar drag space open for window dragging & double-click maximize!
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.y < total_height() &&
        !is_draggable_point(e.button.x, e.button.y)) {
        return true;
    }

    return false;
}

bool TopBar::handle_root_dropdown(const SDL_Event& e) {
    // 1. Root Switcher Dropdown (+ item right-click context menu with numeric scan depth 0..10)
    if (root_dropdown_.open) {
        if (root_ctx_.open && e.type == SDL_KEYDOWN) {
            const SDL_Keycode sym = e.key.keysym.sym;
            if (sym == SDLK_ESCAPE) {
                if (root_ctx_.editing) {
                    root_ctx_.editing = false;
                    root_ctx_.edit_buf.clear();
                } else {
                    close_root_context_menu();
                }
                return true;
            }
            if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                commit_root_ctx_depth_edit();
                return true;
            }
            if (sym == SDLK_BACKSPACE) {
                if (!root_ctx_.editing) {
                    root_ctx_.editing = true;
                    root_ctx_.edit_buf = std::to_string(root_ctx_.depth);
                }
                if (!root_ctx_.edit_buf.empty()) root_ctx_.edit_buf.pop_back();
                return true;
            }
            if (sym == SDLK_LEFT || sym == SDLK_DOWN || sym == SDLK_MINUS || sym == SDLK_KP_MINUS) {
                apply_root_ctx_depth(root_ctx_.depth - 1);
                return true;
            }
            if (sym == SDLK_RIGHT || sym == SDLK_UP || sym == SDLK_PLUS || sym == SDLK_EQUALS ||
                sym == SDLK_KP_PLUS) {
                apply_root_ctx_depth(root_ctx_.depth + 1);
                return true;
            }
            int digit = -1;
            if (sym >= SDLK_0 && sym <= SDLK_9) digit = static_cast<int>(sym - SDLK_0);
            else if (sym >= SDLK_KP_1 && sym <= SDLK_KP_9) digit = 1 + static_cast<int>(sym - SDLK_KP_1);
            else if (sym == SDLK_KP_0) digit = 0;
            if (digit >= 0) {
                if (!root_ctx_.editing) {
                    root_ctx_.editing = true;
                    root_ctx_.edit_buf.clear();
                }
                if (root_ctx_.edit_buf.size() < 2) {
                    root_ctx_.edit_buf.push_back(static_cast<char>('0' + digit));
                } else {
                    root_ctx_.edit_buf.assign(1, static_cast<char>('0' + digit));
                }
                return true;
            }
            return true;
        }

        if (e.type == SDL_MOUSEMOTION) {
            if (root_ctx_.open) {
                root_ctx_.hover_part = 0;
                if (root_ctx_minus_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_.hover_part = 1;
                } else if (root_ctx_val_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_.hover_part = 2;
                } else if (root_ctx_plus_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_.hover_part = 3;
                } else if (root_ctx_item_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_.hover_part = 4;
                }
                if (root_ctx_rect_.contains(e.motion.x, e.motion.y)) return true;
            }
            root_dropdown_.hover_row = -1;
            root_dropdown_.hover_remove = false;
            for (size_t i = 0; i < root_dropdown_.rows.size(); ++i) {
                if (root_dropdown_.rows[i].row_rect.contains(e.motion.x, e.motion.y)) {
                    root_dropdown_.hover_row = static_cast<int>(i);
                    root_dropdown_.hover_remove =
                        root_dropdown_.rows[i].removable &&
                        root_dropdown_.rows[i].remove_rect.contains(e.motion.x, e.motion.y);
                    break;
                }
            }
            if (dropdown_rect_.contains(e.motion.x, e.motion.y)) return true;
        } else if (e.type == SDL_MOUSEBUTTONDOWN) {
            if (e.button.button == SDL_BUTTON_MIDDLE) {
                const bool inside =
                    dropdown_rect_.contains(e.button.x, e.button.y) ||
                    (root_ctx_.open && root_ctx_rect_.contains(e.button.x, e.button.y));
                if (root_ctx_.open) commit_root_ctx_depth_edit();
                close_dropdown();
                return inside;
            }
            if (root_ctx_.open) {
                if (e.button.button == SDL_BUTTON_LEFT) {
                    if (root_ctx_minus_rect_.contains(e.button.x, e.button.y)) {
                        apply_root_ctx_depth(root_ctx_.depth - 1);
                        return true;
                    }
                    if (root_ctx_plus_rect_.contains(e.button.x, e.button.y)) {
                        apply_root_ctx_depth(root_ctx_.depth + 1);
                        return true;
                    }
                    if (root_ctx_val_rect_.contains(e.button.x, e.button.y)) {
                        root_ctx_.editing = true;
                        root_ctx_.edit_buf.clear();
                        return true;
                    }
                    if (root_ctx_item_rect_.contains(e.button.x, e.button.y)) {
                        commit_root_ctx_depth_edit();
                        const int target_idx = root_ctx_.root_index;
                        const bool target_temp = root_ctx_.is_temp;
                        close_root_context_menu();
                        if (target_temp) {
                            if (cb_.on_pin_temp_root) cb_.on_pin_temp_root(target_idx);
                        } else {
                            if (cb_.on_remove_root) cb_.on_remove_root(target_idx);
                        }
                        return true;
                    }
                }
                if (root_ctx_rect_.contains(e.button.x, e.button.y)) {
                    commit_root_ctx_depth_edit();
                    return true;
                }
                // Right-clicking another directory row immediately moves the context menu there
                if (e.button.button == SDL_BUTTON_RIGHT &&
                    dropdown_rect_.contains(e.button.x, e.button.y)) {
                    commit_root_ctx_depth_edit();
                    for (const auto& row : root_dropdown_.rows) {
                        if (row.row_rect.contains(e.button.x, e.button.y) && row.root_index >= 0) {
                            int cur_d = (static_cast<size_t>(row.root_index) < root_depths_.size())
                                            ? root_depths_[static_cast<size_t>(row.root_index)]
                                            : 1;
                            open_root_context_menu(row.root_index, row.is_temp, cur_d,
                                                   e.button.x, e.button.y);
                            return true;
                        }
                    }
                    close_root_context_menu();
                    return true;
                }
                commit_root_ctx_depth_edit();
                close_root_context_menu();
                if (!dropdown_rect_.contains(e.button.x, e.button.y) &&
                    !btn_root_switcher_.bounds().contains(e.button.x, e.button.y)) {
                    close_dropdown();
                }
                return true;
            }

            if (e.button.button == SDL_BUTTON_RIGHT) {
                if (dropdown_rect_.contains(e.button.x, e.button.y)) {
                    for (const auto& row : root_dropdown_.rows) {
                        if (row.row_rect.contains(e.button.x, e.button.y)) {
                            if (row.root_index >= 0) {
                                int cur_d = (static_cast<size_t>(row.root_index) < root_depths_.size())
                                                ? root_depths_[static_cast<size_t>(row.root_index)]
                                                : 1;
                                open_root_context_menu(row.root_index, row.is_temp, cur_d,
                                                       e.button.x, e.button.y);
                            }
                            return true;
                        }
                    }
                    return true;
                }
                close_dropdown();
                return true;
            }

            if (e.button.button == SDL_BUTTON_LEFT) {
                if (dropdown_rect_.contains(e.button.x, e.button.y)) {
                    for (const auto& row : root_dropdown_.rows) {
                        if (row.row_rect.contains(e.button.x, e.button.y)) {
                            if (row.removable && row.remove_rect.contains(e.button.x, e.button.y)) {
                                if (cb_.on_remove_root) cb_.on_remove_root(row.root_index);
                            } else if (row.root_index == -2) {
                                close_dropdown();
                                if (cb_.on_add_folder) cb_.on_add_folder();
                            } else {
                                close_dropdown();
                                if (cb_.on_select_root) cb_.on_select_root(row.root_index);
                            }
                            return true;
                        }
                    }
                    return true;
                } else if (!btn_root_switcher_.bounds().contains(e.button.x, e.button.y)) {
                    close_dropdown();
                    return true;
                }
            } else {
                // Consume middle/other clicks so nothing passes through the open directory list
                if (!dropdown_rect_.contains(e.button.x, e.button.y)) {
                    close_dropdown();
                }
                return true;
            }
        } else if (e.type == SDL_MOUSEBUTTONUP) {
            if (dropdown_rect_.contains(e.button.x, e.button.y) ||
                (root_ctx_.open && root_ctx_rect_.contains(e.button.x, e.button.y))) {
                return true;
            }
        } else if (e.type == SDL_MOUSEWHEEL) {
            if (root_ctx_.open && e.wheel.y != 0) {
                apply_root_ctx_depth(root_ctx_.depth + (e.wheel.y > 0 ? 1 : -1));
            }
            return true;
        }
    }
    return false;
}

bool TopBar::handle_hamburger_menu(const SDL_Event& e) {
    // 2. Hamburger Menu Popover (+ Language & Comic/Scroll Sub-Menus)
    if (hamburger_.open) {
        if (e.type == SDL_MOUSEMOTION) {
            lang_submenu_.hover = -1;
            reader_submenu_.hover = -1;
            if (lang_submenu_.open && lang_submenu_rect_.contains(e.motion.x, e.motion.y)) {
                for (size_t i = 0; i < lang_submenu_.rows.size(); ++i) {
                    if (lang_submenu_.rows[i].rect.contains(e.motion.x, e.motion.y)) {
                        lang_submenu_.hover = static_cast<int>(i);
                        break;
                    }
                }
                return true;
            }
            if (reader_submenu_.open && reader_submenu_rect_.contains(e.motion.x, e.motion.y)) {
                for (size_t i = 0; i < reader_submenu_.rows.size(); ++i) {
                    if (reader_submenu_.rows[i].rect.contains(e.motion.x, e.motion.y)) {
                        reader_submenu_.hover = static_cast<int>(i);
                        break;
                    }
                }
                return true;
            }

            hamburger_.hover_row = -1;
            const int hit = ui::menu_hit_index(hamburger_.rows, e.motion.x, e.motion.y);
            if (hit >= 0) {
                hamburger_.hover_row = hit;
                const MenuItemRow& row = hamburger_.rows[static_cast<size_t>(hit)];
                if (row.action == kMenuLanguage) {
                    lang_submenu_.open = true;
                    reader_submenu_.open = false;
                    rebuild_lang_submenu_rows(row.rect.y);
                } else if (row.action == kMenuComicScrollSub) {
                    reader_submenu_.open = true;
                    lang_submenu_.open = false;
                    rebuild_reader_submenu_rows(row.rect.y);
                } else {
                    lang_submenu_.open = false;
                    reader_submenu_.open = false;
                }
            }
            if (menu_rect_.contains(e.motion.x, e.motion.y)) return true;
        } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            if (lang_submenu_.open && lang_submenu_rect_.contains(e.button.x, e.button.y)) {
                for (const auto& lrow : lang_submenu_.rows) {
                    if (lrow.rect.contains(e.button.x, e.button.y)) {
                        std::string code = lrow.code;
                        close_dropdown();
                        if (cb_.on_select_language) cb_.on_select_language(code);
                        return true;
                    }
                }
                return true;
            }
            if (reader_submenu_.open && reader_submenu_rect_.contains(e.button.x, e.button.y)) {
                const int hit = ui::menu_hit_index(reader_submenu_.rows, e.button.x, e.button.y);
                if (hit >= 0) {
                    const MenuItemRow& rrow = reader_submenu_.rows[static_cast<size_t>(hit)];
                    int rid = rrow.action;
                    if (rid == kMenuComicMargin) {
                        if (cb_.on_cycle_reader_margin) cb_.on_cycle_reader_margin();
                    } else if (rid == kMenuMangaRtl) {
                        if (cb_.on_toggle_manga_rtl) cb_.on_toggle_manga_rtl();
                    } else if (rid == kMenuReverseScroll) {
                        if (cb_.on_toggle_reverse_scroll) cb_.on_toggle_reverse_scroll();
                    } else if (rid == kMenuReverseZoom) {
                        if (cb_.on_toggle_reverse_zoom) cb_.on_toggle_reverse_zoom();
                    } else if (rid == kMenuTouchMomentum) {
                        if (cb_.on_cycle_touch_momentum) cb_.on_cycle_touch_momentum();
                    } else if (rrow.stepper) {
                        const int d = ui::menu_stepper_hit(rrow, e.button.x, e.button.y);
                        if (d != 0 && cb_.on_scroll_speed_delta) {
                            ScrollSpeedTarget target = ScrollSpeedTarget::GalleryTouchpad;
                            if (rid == kMenuGalleryWheelSpeed) target = ScrollSpeedTarget::GalleryWheel;
                            else if (rid == kMenuComicTouchpadSpeed) target = ScrollSpeedTarget::ComicTouchpad;
                            else if (rid == kMenuComicWheelSpeed) target = ScrollSpeedTarget::ComicWheel;
                            else if (rid == kMenuTouchpadAccel) target = ScrollSpeedTarget::TouchpadAccel;
                            cb_.on_scroll_speed_delta(target, d);
                        }
                    }
                    rebuild_reader_submenu_rows(reader_submenu_.anchor_y);
                    return true;
                }
                return true;
            }

            if (menu_rect_.contains(e.button.x, e.button.y)) {
                const int hit = ui::menu_hit_index(hamburger_.rows, e.button.x, e.button.y);
                if (hit >= 0) {
                    const MenuItemRow& row = hamburger_.rows[static_cast<size_t>(hit)];
                    const int id = row.action;
                    auto run_and_close = [&](const std::function<void()>& fn) {
                        close_dropdown();
                        if (fn) fn();
                    };
                    auto run_and_rebuild = [&](const std::function<void()>& fn) {
                        if (fn) fn();
                        rebuild_menu_rows();
                    };

                    if (id >= kMenuDeviceBase) {
                        size_t di = static_cast<size_t>(id - kMenuDeviceBase);
                        close_dropdown();
                        if (di < devices_.size() && cb_.on_open_device_import) {
                            cb_.on_open_device_import(devices_[di]);
                        }
                    } else {
                        switch (id) {
                        case kMenuImportFolder:  run_and_close(cb_.on_open_folder_import); break;
                        case kMenuSlideshow:     run_and_close(cb_.on_toggle_slideshow); break;
                        case kMenuSlideSpeed:    run_and_rebuild(cb_.on_cycle_slideshow_speed); break;
                        case kMenuFilter:        run_and_close(cb_.on_toggle_filter); break;
                        case kMenuSelectPhotos:  run_and_close(cb_.on_enter_select_mode); break;
                        case kMenuRegisterApp:   run_and_close(cb_.on_register_default_app); break;
                        case kMenuCheckUpdates:  run_and_close(cb_.on_check_updates); break;
                        case kMenuSaveEmail:     run_and_close(cb_.on_save_email_copy); break;
                        case kMenuSetWallpaper:  run_and_close(cb_.on_set_wallpaper); break;
                        case kMenuRememberLight: run_and_rebuild(cb_.on_toggle_remember_light_level); break;
                        case kMenuFileManager:   run_and_rebuild(cb_.on_toggle_file_manager); break;
                        case kMenuFramelessTiles:run_and_rebuild(cb_.on_toggle_frameless_tiles); break;
                        case kMenuDarkTheme:     run_and_rebuild(cb_.on_toggle_theme); break;
                        case kMenuCopyImage:     run_and_close(cb_.on_copy_image); break;
                        case kMenuPrintImage:    run_and_close(cb_.on_print_image); break;
                        case kMenuRevealFolder:  run_and_close(cb_.on_reveal_in_folder); break;
                        case kMenuTrashImage:    run_and_close(cb_.on_trash_image); break;
                        case kMenuLanguage:
                            lang_submenu_.open = !lang_submenu_.open;
                            if (lang_submenu_.open) {
                                reader_submenu_.open = false;
                                rebuild_lang_submenu_rows(row.rect.y);
                            }
                            break;
                        case kMenuComicScrollSub:
                            reader_submenu_.open = !reader_submenu_.open;
                            if (reader_submenu_.open) {
                                lang_submenu_.open = false;
                                rebuild_reader_submenu_rows(row.rect.y);
                            }
                            break;
                        default: break;
                        }
                    }
                    return true;
                }
                return true;
            } else if (!btn_menu_.bounds().contains(e.button.x, e.button.y)) {
                close_dropdown();
                return true;
            }
        } else if (e.type == SDL_MOUSEBUTTONDOWN) {
            const bool inside =
                menu_rect_.contains(e.button.x, e.button.y) ||
                (lang_submenu_.open && lang_submenu_rect_.contains(e.button.x, e.button.y)) ||
                (reader_submenu_.open && reader_submenu_rect_.contains(e.button.x, e.button.y));
            if (e.button.button == SDL_BUTTON_MIDDLE) {
                close_dropdown();
                return inside;
            }
            if (!inside) {
                close_dropdown();
            }
            return true;
        }
    }
    return false;
}

bool TopBar::handle_import_opts(const SDL_Event& e) {
    // 3. Import Options Popover
    if (import_opts_.open) {
        if (e.type == SDL_MOUSEMOTION) {
            import_opts_.hover = -1;
            if (imp_dest_btn_rect_.contains(e.motion.x, e.motion.y)) import_opts_.hover = 0;
            else if (imp_sub_toggle_rect_.contains(e.motion.x, e.motion.y)) import_opts_.hover = 1;
            else {
                for (int i = 0; i < 3; ++i) {
                    if (imp_naming_rects_[i].contains(e.motion.x, e.motion.y)) import_opts_.hover = 2 + i;
                }
            }
            if (import_opts_rect_.contains(e.motion.x, e.motion.y)) return true;
        } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            if (import_opts_rect_.contains(e.button.x, e.button.y)) {
                if (imp_dest_btn_rect_.contains(e.button.x, e.button.y)) {
                    if (cb_.on_import_choose_dest) cb_.on_import_choose_dest();
                } else if (imp_sub_toggle_rect_.contains(e.button.x, e.button.y)) {
                    if (cb_.on_import_toggle_subfolders) cb_.on_import_toggle_subfolders();
                } else if (import_use_subfolders_) {
                    static const ImportNaming kOpts[3] = {
                        ImportNaming::YearMonthDay,
                        ImportNaming::YearMonth,
                        ImportNaming::YearSlashYMD,
                    };
                    for (int i = 0; i < 3; ++i) {
                        if (imp_naming_rects_[i].contains(e.button.x, e.button.y)) {
                            if (cb_.on_import_set_naming) cb_.on_import_set_naming(kOpts[i]);
                            break;
                        }
                    }
                }
                return true;
            } else if (!btn_imp_opts_.bounds().contains(e.button.x, e.button.y)) {
                close_dropdown();
                return true;
            }
        } else if (e.type == SDL_MOUSEBUTTONDOWN) {
            const bool inside = import_opts_rect_.contains(e.button.x, e.button.y);
            if (e.button.button == SDL_BUTTON_MIDDLE) {
                close_dropdown();
                return inside;
            }
            if (!inside) {
                close_dropdown();
            }
            return true;
        }
    }
    return false;
}

bool TopBar::handle_edit_more_popover(const SDL_Event& e) {
    // 4. PhotoEngine "More v" Popover
    if (edit_more_open_) {
        bool was_dragging_adv = slider_exposure_.dragging() || slider_shadows_.dragging() ||
                                slider_highlights_.dragging() || slider_sharpen_.dragging() ||
                                slider_vignette_.dragging() || slider_straighten_.dragging();
        if (dispatch_with_slider_commit(edit_more_widgets_, e, was_dragging_adv,
                                        cb_.on_edit_commit_history)) {
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN) {
            const bool inside = edit_more_rect_.contains(e.button.x, e.button.y);
            if (e.button.button == SDL_BUTTON_MIDDLE) {
                close_dropdown();
                return inside;
            }
            if (inside) return true;
            if (!btn_edit_more_.bounds().contains(e.button.x, e.button.y)) {
                close_dropdown();
                return true;
            }
        }
    }
    return false;
}

bool TopBar::wants_hand_cursor() const noexcept {
    if (root_dropdown_.open && root_ctx_.open && root_ctx_.hover_part > 0) return true;
    if (root_dropdown_.open && root_dropdown_.hover_row >= 0) return true;
    if (hamburger_.open && hamburger_.hover_row >= 0) return true;
    if (hamburger_.open && lang_submenu_.open && lang_submenu_.hover >= 0) return true;
    if (hamburger_.open && reader_submenu_.open && reader_submenu_.hover >= 0) return true;
    if (import_opts_.open && import_opts_.hover >= 0) return true;

    return all_widgets_.wants_hand_cursor();
}

} // namespace kujira
