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


int LightboxView::anim_frames_within_budget(int total_frames, uint64_t frame_pixels) {
    const int limit = std::min(total_frames, kAnimMaxFrames);
    if (limit <= 0) return 0;
    if (frame_pixels == 0) return limit;
    const uint64_t max_by_budget = kAnimPixelBudget / frame_pixels;
    const uint64_t capped = std::max<uint64_t>(max_by_budget, 1); // always decode >= 1 frame
    return static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(limit), capped));
}

LightboxView::LightboxView() = default;

LightboxView::~LightboxView() {
    shutdown();
}

void LightboxView::shutdown() {
    if (active_load_) {
        active_load_->cancel.store(true, std::memory_order_release);
    }
    loader_pool_.shutdown();
    close();
}

void LightboxView::close() {
    if (active_load_) {
        active_load_->cancel.store(true, std::memory_order_release);
        active_load_.reset();
    }
    loader_pool_.clear_view_jobs();
    touch_tracker_.clear();
    touch_swipe_active_ = false;
    destroy_textures(false);
    full_surface_.reset();
    preview_base_.reset();
    images_.clear();
    index_ = 0;
    edit_mode_ = false;
    crop_mode_ = false;
    compare_original_ = false;
    slideshow_active_ = false;
    slideshow_paused_ = false;
    info_open_ = false;
    close_context_menu();
    edit_params_.reset();
    history_.reset();
}

void LightboxView::destroy_textures(bool keep_fade) {
    if (keep_fade && display_texture_) {
        if (fade_texture_) SDL_DestroyTexture(fade_texture_);
        fade_texture_ = display_texture_;
        fade_w_ = tex_w_;
        fade_h_ = tex_h_;
        fade_alpha_ = 1.0;
        display_texture_ = nullptr;
    } else {
        if (display_texture_) {
            SDL_DestroyTexture(display_texture_);
            display_texture_ = nullptr;
        }
        if (!keep_fade && fade_texture_) {
            SDL_DestroyTexture(fade_texture_);
            fade_texture_ = nullptr;
            fade_alpha_ = 0.0;
        }
    }
    if (original_texture_) {
        SDL_DestroyTexture(original_texture_);
        original_texture_ = nullptr;
    }
    for (SDL_Texture* t : anim_textures_) {
        if (t) SDL_DestroyTexture(t);
    }
    anim_textures_.clear();
    anim_surfaces_.clear();
    anim_delays_ms_.clear();
    anim_frame_idx_ = 0;
    anim_accum_ms_ = 0.0;
    tex_w_ = 0;
    tex_h_ = 0;
}

void LightboxView::reset_current_exif() {
    // EXIF now arrives with the async LoadJob (published in update()), so navigation
    // only clears stale info here instead of doing a synchronous disk read.
    current_exif_ = ExifInfo{};
}

void LightboxView::open(std::vector<MediaKey> images, size_t start_index) {
    close();
    images_ = std::move(images);
    if (images_.empty()) return;
    index_ = std::min(start_index, images_.size() - 1);
    reset_zoom();
    close_context_menu();
    edit_params_.reset();
    history_.reset(edit_params_);
    last_click_ticks_ = 0;
    edit_mode_ = false;
    crop_mode_ = false;
    compare_original_ = false;
    reset_current_exif();
    start_async_load(false);
    if (callbacks_.on_changed) callbacks_.on_changed();
}

bool LightboxView::next_image(bool wrap) {
    if (images_.empty()) return false;
    if (index_ + 1 >= images_.size()) {
        if (!wrap || images_.size() <= 1) return false;
        index_ = 0;
    } else {
        ++index_;
    }
    reset_zoom();
    close_context_menu();
    edit_params_.reset();
    history_.reset(edit_params_);
    crop_mode_ = false;
    compare_original_ = false;
    slideshow_timer_armed_ = false;
    reset_current_exif();
    start_async_load(slideshow_active_);
    if (callbacks_.on_changed) callbacks_.on_changed();
    return true;
}

bool LightboxView::prev_image() {
    if (images_.empty() || index_ == 0) return false;
    --index_;
    reset_zoom();
    close_context_menu();
    edit_params_.reset();
    history_.reset(edit_params_);
    crop_mode_ = false;
    compare_original_ = false;
    slideshow_timer_armed_ = false;
    reset_current_exif();
    start_async_load(false);
    if (callbacks_.on_changed) callbacks_.on_changed();
    return true;
}

bool LightboxView::remove_current_image() {
    if (images_.empty() || index_ >= images_.size()) return false;
    images_.erase(images_.begin() + static_cast<ptrdiff_t>(index_));
    if (images_.empty()) {
        close();
        return false;
    }
    if (index_ >= images_.size()) index_ = images_.size() - 1;
    reset_zoom();
    close_context_menu();
    edit_params_.reset();
    history_.reset(edit_params_);
    crop_mode_ = false;
    compare_original_ = false;
    reset_current_exif();
    start_async_load(false);
    if (callbacks_.on_changed) callbacks_.on_changed();
    return true;
}

bool LightboxView::sync_image_list(std::vector<MediaKey> updated) {
    if (updated.empty()) {
        close();
        return false;
    }

    const MediaKey* cur = current_media();
    if (cur) {
        const std::string cur_id = cur->unique_id();
        for (size_t i = 0; i < updated.size(); ++i) {
            if (updated[i].unique_id() == cur_id) {
                images_ = std::move(updated);
                index_ = i;
                if (callbacks_.on_changed) callbacks_.on_changed();
                return true;
            }
        }
    }

    images_ = std::move(updated);
    if (index_ >= images_.size()) index_ = images_.size() - 1;
    reset_zoom();
    close_context_menu();
    edit_params_.reset();
    history_.reset(edit_params_);
    crop_mode_ = false;
    compare_original_ = false;
    reset_current_exif();
    start_async_load(false);
    if (callbacks_.on_changed) callbacks_.on_changed();
    return true;
}

const MediaKey* LightboxView::current_media() const noexcept {
    if (index_ >= images_.size()) return nullptr;
    return &images_[index_];
}

std::string LightboxView::current_title() const {
    const MediaKey* mk = current_media();
    if (!mk) return {};
    if (mk->is_archive_member()) {
        auto slash = mk->archive_entry.rfind('/');
        return slash == std::string::npos ? mk->archive_entry : mk->archive_entry.substr(slash + 1);
    }
    return path_filename_utf8(mk->file_path);
}

std::string LightboxView::current_subtitle() const {
    if (images_.empty()) return {};
    std::string s = std::to_string(index_ + 1) + " / " + std::to_string(images_.size());
    if (full_surface_) {
        s += "   " + std::to_string(full_surface_->w) + "x" + std::to_string(full_surface_->h);
    }
    if (slideshow_active_) {
        s += slideshow_paused_ ? "   [Slideshow Paused]" : "   [Slideshow]";
    }
    return s;
}

void LightboxView::start_async_load(bool keep_crossfade) {
    const MediaKey* mk = current_media();
    if (!mk) return;

    destroy_textures(keep_crossfade);
    full_surface_.reset();
    preview_base_.reset();
    load_failed_ = false;

    if (active_load_) {
        active_load_->cancel.store(true, std::memory_order_release);
    }
    auto job = std::make_shared<LoadJob>();
    active_load_ = job;

    const uint64_t gen = loader_pool_.clear_view_jobs();
    MediaKey key_copy = *mk;
    loader_pool_.enqueue(100, gen, [job, key_copy = std::move(key_copy)]() {
        if (job->cancel.load(std::memory_order_acquire)) return;

        std::vector<SurfacePtr> anim_frames;
        std::vector<int> anim_delays;
        SurfacePtr loaded;

#if SDL_IMAGE_VERSION_ATLEAST(2, 6, 0)
        auto ext_is_animatable = [](const std::string& name) {
            const auto dot = name.rfind('.');
            if (dot == std::string::npos) return false;
            const std::string ext = ascii_lower(name.substr(dot));
            return ext == ".gif" || ext == ".webp";
        };
        const std::string probe_name = key_copy.is_archive_member()
                                           ? key_copy.archive_entry
                                           : path_filename_utf8(key_copy.file_path);
        if (!key_copy.is_wpd_object() && ext_is_animatable(probe_name)) {
            IMG_Animation* anim = nullptr;
            if (key_copy.is_archive_member()) {
                std::vector<uint8_t> bytes;
                if (ZipArchive::extract_file(key_copy.file_path, key_copy.archive_entry, bytes) &&
                    !bytes.empty()) {
                    SDL_RWops* rw =
                        SDL_RWFromConstMem(bytes.data(), static_cast<int>(bytes.size()));
                    if (rw) anim = IMG_LoadAnimation_RW(rw, 1);
                }
            } else {
                anim = IMG_LoadAnimation(path_to_utf8(key_copy.file_path).c_str());
            }
            if (anim) {
                if (anim->count > 1) {
                    // Bound by frame count AND total pixels: full-resolution frames are
                    // ~4 B/pixel, so 240 frames of a large GIF would otherwise exceed a GB.
                    const uint64_t first_pixels =
                        (anim->frames[0] && anim->frames[0]->w > 0 && anim->frames[0]->h > 0)
                            ? static_cast<uint64_t>(anim->frames[0]->w) *
                                  static_cast<uint64_t>(anim->frames[0]->h)
                            : 0ULL;
                    const int max_frames = anim_frames_within_budget(anim->count, first_pixels);
                    uint64_t used_pixels = 0;
                    anim_frames.reserve(static_cast<size_t>(max_frames));
                    anim_delays.reserve(static_cast<size_t>(max_frames));
                    for (int i = 0; i < max_frames; ++i) {
                        if (job->cancel.load(std::memory_order_acquire)) break;
                        SurfacePtr rgba = image_ops::to_rgba32(anim->frames[i]);
                        if (!rgba) continue;
                        const uint64_t frame_pixels = static_cast<uint64_t>(rgba->w) *
                                                      static_cast<uint64_t>(rgba->h);
                        if (!anim_frames.empty() && used_pixels + frame_pixels > kAnimPixelBudget) {
                            break; // defensive: mixed-size frames still respect the budget
                        }
                        used_pixels += frame_pixels;
                        int d = (anim->delays && anim->delays[i] > 0) ? anim->delays[i] : 100;
                        anim_frames.push_back(std::move(rgba));
                        anim_delays.push_back(std::clamp(d, 20, 5000));
                    }
                    if (!anim_frames.empty()) {
                        loaded = image_ops::to_rgba32(anim_frames[0].get());
                    }
                }
                IMG_FreeAnimation(anim);
            }
        }
#endif

        if (!loaded && !job->cancel.load(std::memory_order_acquire)) {
            loaded = image_ops::load_media_surface(key_copy);
        }
        if (job->cancel.load(std::memory_order_acquire)) return;
        ExifInfo exif;
        if (!key_copy.is_archive_member()) {
            exif = read_jpeg_exif(key_copy.file_path);
        }
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->surface = std::move(loaded);
            job->anim_frames = std::move(anim_frames);
            job->anim_delays_ms = std::move(anim_delays);
            job->exif = std::move(exif);
        }
        job->finished.store(true, std::memory_order_release);
    });
}

void LightboxView::reset_zoom() {
    zoom_ = 1.0;
    pan_x_ = 0.0;
    pan_y_ = 0.0;
}

void LightboxView::zoom_at(double new_zoom, int screen_x, int screen_y, const Rect& viewport) {
    new_zoom = std::clamp(new_zoom, 0.5, 8.0);
    if (new_zoom <= 1.02 && zoom_ > 1.02 && new_zoom < zoom_) {
        reset_zoom();
        return;
    }

    const double old_zoom = zoom_;
    if (std::abs(new_zoom - old_zoom) < 1e-5) return;

    const double vcx = viewport.x + viewport.w * 0.5;
    const double vcy = viewport.y + viewport.h * 0.5;
    const double ratio = new_zoom / old_zoom;

    pan_x_ = (screen_x - vcx) - (screen_x - vcx - pan_x_) * ratio;
    pan_y_ = (screen_y - vcy) - (screen_y - vcy - pan_y_) * ratio;
    zoom_ = new_zoom;

    if (zoom_ <= 1.0) {
        pan_x_ = 0.0;
        pan_y_ = 0.0;
    }
}

void LightboxView::rotate_cw() {
    edit_params_.rotation_steps = (edit_params_.rotation_steps + 1) % 4;
    history_.push(edit_params_);
    preview_dirty_ = true;
}

void LightboxView::rotate_ccw() {
    edit_params_.rotation_steps = (edit_params_.rotation_steps + 3) % 4;
    history_.push(edit_params_);
    preview_dirty_ = true;
}

void LightboxView::flip_h() {
    edit_params_.flip_h = !edit_params_.flip_h;
    history_.push(edit_params_);
    preview_dirty_ = true;
}

void LightboxView::set_edit_mode(bool enabled) {
    edit_mode_ = enabled;
    if (enabled) {
        slideshow_active_ = false;
    } else {
        crop_mode_ = false;
        compare_original_ = false;
    }
    preview_dirty_ = true;
}

void LightboxView::set_edit_params(const EditParams& params, bool push_history) {
    edit_params_.brightness = params.brightness;
    edit_params_.contrast = params.contrast;
    edit_params_.saturation = params.saturation;
    edit_params_.warmth = params.warmth;
    edit_params_.exposure = params.exposure;
    edit_params_.shadows = params.shadows;
    edit_params_.highlights = params.highlights;
    edit_params_.sharpen = params.sharpen;
    edit_params_.vignette = params.vignette;
    edit_params_.straighten_deg = params.straighten_deg;
    edit_params_.preset = params.preset;
    if (push_history) history_.push(edit_params_);
    preview_dirty_ = true;
}

void LightboxView::commit_edit_history() {
    history_.push(edit_params_);
}

bool LightboxView::undo_edit() {
    if (!history_.can_undo()) return false;
    edit_params_ = history_.undo();
    preview_dirty_ = true;
    if (callbacks_.on_changed) callbacks_.on_changed();
    return true;
}

bool LightboxView::redo_edit() {
    if (!history_.can_redo()) return false;
    edit_params_ = history_.redo();
    preview_dirty_ = true;
    if (callbacks_.on_changed) callbacks_.on_changed();
    return true;
}

void LightboxView::apply_auto_enhance() {
    SDL_Surface* src = preview_base_ ? preview_base_.get() : full_surface_.get();
    if (!src) return;
    edit_params_ = photo_engine::compute_auto_enhance(src, edit_params_);
    history_.push(edit_params_);
    preview_dirty_ = true;
    if (callbacks_.on_changed) callbacks_.on_changed();
}

void LightboxView::set_preset(PhotoPreset preset) {
    edit_params_.preset = preset;
    history_.push(edit_params_);
    preview_dirty_ = true;
    if (callbacks_.on_changed) callbacks_.on_changed();
}

void LightboxView::reset_edits() {
    edit_params_.reset();
    history_.push(edit_params_);
    crop_mode_ = false;
    compare_original_ = false;
    crop_aspect_ = CropAspect::Free;
    preview_dirty_ = true;
    if (callbacks_.on_changed) callbacks_.on_changed();
}

void LightboxView::set_crop_mode(bool enabled) {
    crop_mode_ = enabled;
    if (crop_mode_) {
        reset_zoom();
        compare_original_ = false;
        if (!edit_params_.has_crop()) {
            edit_params_.crop_x0 = 0.10f;
            edit_params_.crop_y0 = 0.10f;
            edit_params_.crop_x1 = 0.90f;
            edit_params_.crop_y1 = 0.90f;
            enforce_crop_aspect(CropHandle::BottomRight);
        }
    } else {
        history_.push(edit_params_);
    }
    preview_dirty_ = true;
}

void LightboxView::cycle_crop_aspect() {
    switch (crop_aspect_) {
        case CropAspect::Free:      crop_aspect_ = CropAspect::Square1x1; break;
        case CropAspect::Square1x1: crop_aspect_ = CropAspect::Photo4x3; break;
        case CropAspect::Photo4x3:  crop_aspect_ = CropAspect::Wide16x9; break;
        case CropAspect::Wide16x9:  crop_aspect_ = CropAspect::Free; break;
    }
    enforce_crop_aspect(CropHandle::BottomRight);
}

std::string LightboxView::crop_aspect_label() const {
    switch (crop_aspect_) {
        case CropAspect::Free:      return "Free";
        case CropAspect::Square1x1: return "1:1";
        case CropAspect::Photo4x3:  return "4:3";
        case CropAspect::Wide16x9:  return "16:9";
    }
    return "Free";
}

void LightboxView::set_slideshow(bool active, double interval_sec) {
    slideshow_active_ = active;
    slideshow_paused_ = false;
    slideshow_interval_ = std::clamp(interval_sec, 2.0, 30.0);
    slideshow_slide_start_ = std::chrono::steady_clock::now();
    slideshow_timer_armed_ = (display_texture_ != nullptr);
    if (active) {
        edit_mode_ = false;
        crop_mode_ = false;
        reset_zoom();
    }
    if (callbacks_.on_changed) callbacks_.on_changed();
}

void LightboxView::enforce_crop_aspect(CropHandle anchor) {
    if (crop_aspect_ == CropAspect::Free || tex_w_ <= 0 || tex_h_ <= 0) return;

    float target_ratio = 1.0f;
    if (crop_aspect_ == CropAspect::Photo4x3) target_ratio = 4.0f / 3.0f;
    else if (crop_aspect_ == CropAspect::Wide16x9) target_ratio = 16.0f / 9.0f;

    float img_ratio = static_cast<float>(tex_w_) / static_cast<float>(tex_h_);
    float norm_w = std::max(0.05f, edit_params_.crop_x1 - edit_params_.crop_x0);
    float norm_h = (norm_w * img_ratio) / target_ratio;

    if (norm_h > 1.0f) {
        norm_h = 1.0f;
        norm_w = std::min(1.0f, (norm_h * target_ratio) / img_ratio);
    }

    if (anchor == CropHandle::TopLeft || anchor == CropHandle::TopRight) {
        edit_params_.crop_y0 = std::clamp(edit_params_.crop_y1 - norm_h, 0.0f, 1.0f - 0.05f);
        edit_params_.crop_y1 = std::min(1.0f, edit_params_.crop_y0 + norm_h);
    } else {
        edit_params_.crop_y1 = std::clamp(edit_params_.crop_y0 + norm_h, 0.05f, 1.0f);
        edit_params_.crop_y0 = std::max(0.0f, edit_params_.crop_y1 - norm_h);
    }

    if (anchor == CropHandle::TopLeft || anchor == CropHandle::BottomLeft) {
        edit_params_.crop_x0 = std::clamp(edit_params_.crop_x1 - norm_w, 0.0f, 1.0f - 0.05f);
    } else {
        edit_params_.crop_x1 = std::clamp(edit_params_.crop_x0 + norm_w, 0.05f, 1.0f);
    }
}

std::filesystem::path LightboxView::save_edited_copy() {
    const MediaKey* mk = current_media();
    if (!mk || !full_surface_) return {};

    std::filesystem::path base_path = mk->file_path;
    if (mk->is_archive_member()) {
        std::string entry_stem = path_stem_utf8(utf8_to_path(mk->archive_entry));
        base_path = mk->file_path.parent_path() /
                    utf8_to_path(path_stem_utf8(mk->file_path) + "_" + entry_stem + ".png");
    }

    SurfacePtr edited = image_ops::apply_full_edits(full_surface_.get(), edit_params_);
    if (!edited) return {};

    std::filesystem::path out_path = image_ops::make_edited_copy_path(base_path);
    if (!image_ops::save_surface(edited.get(), out_path, 92)) {
        return {};
    }
    return out_path;
}

std::filesystem::path LightboxView::save_email_copy(int max_dim) {
    const MediaKey* mk = current_media();
    if (!mk || !full_surface_) return {};

    SurfacePtr edited = image_ops::apply_full_edits(full_surface_.get(), edit_params_);
    if (!edited) return {};

    SurfacePtr resized = image_ops::downscale_box(edited.get(), std::clamp(max_dim, 640, 3840));
    if (!resized) return {};

    std::filesystem::path dir = mk->file_path.parent_path();
    std::string stem = mk->is_archive_member()
                           ? (path_stem_utf8(mk->file_path) + "_" +
                              path_stem_utf8(utf8_to_path(mk->archive_entry)))
                           : path_stem_utf8(mk->file_path);

    std::error_code ec;
    std::filesystem::path out_path = dir / utf8_to_path(stem + "_email.jpg");
    int suffix = 2;
    while (std::filesystem::exists(out_path, ec)) {
        out_path = dir / utf8_to_path(stem + "_email_" + std::to_string(suffix++) + ".jpg");
    }

    if (!image_ops::save_surface(resized.get(), out_path, 85)) {
        return {};
    }
    return out_path;
}

void LightboxView::rebuild_preview_texture(SDL_Renderer* r) {
    if (!r || !full_surface_) return;

    // Keep fade_texture_ untouched during rebuild
    if (display_texture_) {
        SDL_DestroyTexture(display_texture_);
        display_texture_ = nullptr;
    }

    if (!original_texture_) {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        original_texture_ = SDL_CreateTextureFromSurface(r, full_surface_.get());
        if (original_texture_) SDL_SetTextureBlendMode(original_texture_, SDL_BLENDMODE_BLEND);
    }

    SDL_Surface* base = full_surface_.get();
    if (edit_mode_ && !edit_params_.is_identity()) {
        if (!preview_base_) {
            preview_base_ = image_ops::downscale_box(full_surface_.get(), 1440);
        }
        if (preview_base_) base = preview_base_.get();
    }

    EditParams preview_params = edit_params_;
    if (crop_mode_) {
        preview_params.crop_x0 = 0.0f;
        preview_params.crop_y0 = 0.0f;
        preview_params.crop_x1 = 1.0f;
        preview_params.crop_y1 = 1.0f;
    }

    SurfacePtr processed;
    SDL_Surface* upload_src = base;
    if (!preview_params.is_identity()) {
        processed = image_ops::apply_full_edits(base, preview_params);
        if (processed) upload_src = processed.get();
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    display_texture_ = SDL_CreateTextureFromSurface(r, upload_src);
    if (display_texture_) {
        SDL_SetTextureBlendMode(display_texture_, SDL_BLENDMODE_BLEND);
        tex_w_ = upload_src->w;
        tex_h_ = upload_src->h;
    }
    preview_dirty_ = false;
}

bool LightboxView::update(double dt_seconds, SDL_Renderer* r) {
    bool changed = false;
    SurfacePtr arrived;
    std::vector<SurfacePtr> arrived_anim;
    std::vector<int> arrived_delays;
    ExifInfo arrived_exif;
    bool exif_arrived = false;
    if (active_load_ && active_load_->finished.exchange(false, std::memory_order_acq_rel)) {
        std::lock_guard<std::mutex> lock(active_load_->mutex);
        arrived = std::move(active_load_->surface);
        arrived_anim = std::move(active_load_->anim_frames);
        arrived_delays = std::move(active_load_->anim_delays_ms);
        arrived_exif = std::move(active_load_->exif);
        exif_arrived = true;
        active_load_.reset();
    }

    if (exif_arrived) {
        current_exif_ = std::move(arrived_exif);
        if (!arrived) {
            load_failed_ = true;
            changed = true;
        }
    }

    if (arrived) {
        full_surface_ = std::move(arrived);
        preview_base_.reset();
        if (original_texture_) {
            SDL_DestroyTexture(original_texture_);
            original_texture_ = nullptr;
        }
        for (SDL_Texture* t : anim_textures_) {
            if (t) SDL_DestroyTexture(t);
        }
        anim_textures_.clear();
        anim_surfaces_ = std::move(arrived_anim);
        anim_delays_ms_ = std::move(arrived_delays);
        anim_textures_.assign(anim_surfaces_.size(), nullptr);
        anim_frame_idx_ = 0;
        anim_accum_ms_ = 0.0;
        preview_dirty_ = true;
        changed = true;
        if (callbacks_.on_changed) callbacks_.on_changed();
    }

    // Advance animated GIF / WebP playback smoothly (lazy per-frame GPU texture upload)
    if (anim_surfaces_.size() > 1 && !edit_mode_ && !compare_original_ && r) {
        if (anim_frame_idx_ < anim_surfaces_.size() && !anim_textures_[anim_frame_idx_] &&
            anim_surfaces_[anim_frame_idx_]) {
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
            anim_textures_[anim_frame_idx_] =
                SDL_CreateTextureFromSurface(r, anim_surfaces_[anim_frame_idx_].get());
            if (anim_textures_[anim_frame_idx_]) {
                SDL_SetTextureBlendMode(anim_textures_[anim_frame_idx_], SDL_BLENDMODE_BLEND);
            }
            changed = true;
        }
        anim_accum_ms_ += dt_seconds * 1000.0;
        const int cur_delay =
            (anim_frame_idx_ < anim_delays_ms_.size()) ? anim_delays_ms_[anim_frame_idx_] : 100;
        if (anim_accum_ms_ >= static_cast<double>(cur_delay)) {
            anim_accum_ms_ = std::fmod(anim_accum_ms_, static_cast<double>(cur_delay));
            anim_frame_idx_ = (anim_frame_idx_ + 1) % anim_surfaces_.size();
            if (!anim_textures_[anim_frame_idx_] && anim_surfaces_[anim_frame_idx_]) {
                SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
                anim_textures_[anim_frame_idx_] =
                    SDL_CreateTextureFromSurface(r, anim_surfaces_[anim_frame_idx_].get());
                if (anim_textures_[anim_frame_idx_]) {
                    SDL_SetTextureBlendMode(anim_textures_[anim_frame_idx_], SDL_BLENDMODE_BLEND);
                }
            }
            changed = true;
        }
    }

    if (preview_dirty_ && full_surface_ && r) {
        rebuild_preview_texture(r);
        changed = true;
        if (slideshow_active_ && !slideshow_timer_armed_) {
            slideshow_slide_start_ = std::chrono::steady_clock::now();
            slideshow_timer_armed_ = true;
        }
    }

    // Smooth slideshow crossfade decay (~0.55s)
    if (fade_texture_) {
        fade_alpha_ -= dt_seconds * 1.85;
        changed = true;
        if (fade_alpha_ <= 0.0) {
            fade_alpha_ = 0.0;
            SDL_DestroyTexture(fade_texture_);
            fade_texture_ = nullptr;
        }
    }

    // Slideshow auto-advance using exact wall-clock time
    if (slideshow_active_ && !slideshow_paused_ && images_.size() > 1 && display_texture_) {
        if (!slideshow_timer_armed_) {
            slideshow_slide_start_ = std::chrono::steady_clock::now();
            slideshow_timer_armed_ = true;
        } else {
            double elapsed = std::chrono::duration<double>(
                                 std::chrono::steady_clock::now() - slideshow_slide_start_)
                                 .count();
            if (elapsed >= slideshow_interval_) {
                slideshow_timer_armed_ = false;
                next_image(true);
                changed = true;
            }
        }
    }
    return changed;
}

Rect LightboxView::compute_image_screen_rect(const Rect& viewport) const noexcept {
    int iw = tex_w_ > 0 ? tex_w_ : 800;
    int ih = tex_h_ > 0 ? tex_h_ : 600;
    const int pad = crop_mode_ ? 36 : 24;
    Rect inner{viewport.x + pad, viewport.y + pad,
               std::max(1, viewport.w - pad * 2), std::max(1, viewport.h - pad * 2)};
    Rect fit = ui_draw::fit_aspect(iw, ih, inner);

    int w = std::max(1, static_cast<int>(std::lround(fit.w * zoom_)));
    int h = std::max(1, static_cast<int>(std::lround(fit.h * zoom_)));
    int cx = viewport.x + viewport.w / 2 + static_cast<int>(std::lround(pan_x_));
    int cy = viewport.y + viewport.h / 2 + static_cast<int>(std::lround(pan_y_));
    return Rect{cx - w / 2, cy - h / 2, w, h};
}

Rect LightboxView::compute_crop_screen_rect(const Rect& img_rect) const noexcept {
    int x0 = img_rect.x + static_cast<int>(std::lround(edit_params_.crop_x0 * img_rect.w));
    int y0 = img_rect.y + static_cast<int>(std::lround(edit_params_.crop_y0 * img_rect.h));
    int x1 = img_rect.x + static_cast<int>(std::lround(edit_params_.crop_x1 * img_rect.w));
    int y1 = img_rect.y + static_cast<int>(std::lround(edit_params_.crop_y1 * img_rect.h));
    return Rect{x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0)};
}

LightboxView::CropHandle LightboxView::hit_test_crop(int mx, int my, const Rect& img_rect) const noexcept {
    Rect cr = compute_crop_screen_rect(img_rect);
    const int hr = 14;
    auto near_pt = [mx, my, hr](int px, int py) {
        return std::abs(mx - px) <= hr && std::abs(my - py) <= hr;
    };
    if (near_pt(cr.x, cr.y)) return CropHandle::TopLeft;
    if (near_pt(cr.x + cr.w, cr.y)) return CropHandle::TopRight;
    if (near_pt(cr.x, cr.y + cr.h)) return CropHandle::BottomLeft;
    if (near_pt(cr.x + cr.w, cr.y + cr.h)) return CropHandle::BottomRight;
    if (cr.contains(mx, my)) return CropHandle::Move;
    return CropHandle::None;
}


} // namespace kujira

