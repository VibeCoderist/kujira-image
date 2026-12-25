#include "views/LightboxView.hpp"
#include "core/I18n.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "index/ZipArchive.hpp"
#include "media/ThumbCache.hpp"
#include "ui/FontManager.hpp"
#include "ui/MouseState.hpp"
#include "ui/Theme.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace kujira {

namespace {

std::string format_file_size(uint64_t bytes) {
    char buf[32];
    if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

} // namespace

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
    if (on_changed_) on_changed_();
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
    if (on_changed_) on_changed_();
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
    if (on_changed_) on_changed_();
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
    if (on_changed_) on_changed_();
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
                if (on_changed_) on_changed_();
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
    if (on_changed_) on_changed_();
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
    if (on_changed_) on_changed_();
    return true;
}

bool LightboxView::redo_edit() {
    if (!history_.can_redo()) return false;
    edit_params_ = history_.redo();
    preview_dirty_ = true;
    if (on_changed_) on_changed_();
    return true;
}

void LightboxView::apply_auto_enhance() {
    SDL_Surface* src = preview_base_ ? preview_base_.get() : full_surface_.get();
    if (!src) return;
    edit_params_ = photo_engine::compute_auto_enhance(src, edit_params_);
    history_.push(edit_params_);
    preview_dirty_ = true;
    if (on_changed_) on_changed_();
}

void LightboxView::set_preset(PhotoPreset preset) {
    edit_params_.preset = preset;
    history_.push(edit_params_);
    preview_dirty_ = true;
    if (on_changed_) on_changed_();
}

void LightboxView::reset_edits() {
    edit_params_.reset();
    history_.push(edit_params_);
    crop_mode_ = false;
    compare_original_ = false;
    crop_aspect_ = CropAspect::Free;
    preview_dirty_ = true;
    if (on_changed_) on_changed_();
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
    if (on_changed_) on_changed_();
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
        if (on_changed_) on_changed_();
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
        ContextMenuRow row;
        row.action = act;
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

    const int menu_w = 268;
    const int pad_y = 6;
    const int row_h = 32;
    const int row_gap = 2;
    const int sep_extra = 9;

    int total_h = pad_y * 2;
    for (size_t i = 0; i < ctx_rows_.size(); ++i) {
        if (ctx_rows_[i].separator_before) total_h += sep_extra;
        total_h += row_h;
        if (i + 1 < ctx_rows_.size()) total_h += row_gap;
    }

    int x = mx;
    int y = my;
    if (x + menu_w > viewport.x + viewport.w - 8) x = mx - menu_w;
    if (y + total_h > viewport.y + viewport.h - 8) y = my - total_h;
    x = std::clamp(x, viewport.x + 8, std::max(viewport.x + 8, viewport.x + viewport.w - menu_w - 8));
    y = std::clamp(y, viewport.y + 8, std::max(viewport.y + 8, viewport.y + viewport.h - total_h - 8));

    ctx_rect_ = Rect{x, y, menu_w, total_h};
    int cy = y + pad_y;
    for (auto& row : ctx_rows_) {
        if (row.separator_before) cy += sep_extra;
        row.rect = Rect{x + 6, cy, menu_w - 12, row_h};
        cy += row_h + row_gap;
    }
    ctx_open_ = true;
    ctx_hover_ = -1;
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

bool LightboxView::handle_context_menu_input(const SDL_Event& e, const Rect& viewport) {
    // Right-click context menu interaction (captures clicks & hover while open)
    if (ctx_open_) {
        if (e.type == SDL_MOUSEMOTION) {
            ctx_hover_ = -1;
            for (size_t i = 0; i < ctx_rows_.size(); ++i) {
                if (ctx_rows_[i].rect.contains(e.motion.x, e.motion.y)) {
                    ctx_hover_ = static_cast<int>(i);
                    break;
                }
            }
            hover_prev_ = false;
            hover_next_ = false;
            return ctx_rect_.contains(e.motion.x, e.motion.y);
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            for (const auto& row : ctx_rows_) {
                if (row.rect.contains(e.button.x, e.button.y)) {
                    LightboxContextAction act = row.action;
                    close_context_menu();
                    if (on_context_action_) on_context_action_(act);
                    return true;
                }
            }
            close_context_menu();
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
                if (const MediaKey* mk = current_media(); mk && on_reveal_folder_) {
                    on_reveal_folder_(mk->file_path);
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
            return true;
        }
        return false;
    }

    if (e.type == SDL_FINGERMOTION && !crop_mode_) {
        double dx_norm = 0.0, dy_norm = 0.0, scale = 1.0, cx_px = 0.0, cy_px = 0.0;
        const bool got_pinch = touch_tracker_.on_finger_motion(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, e.tfinger.dx, e.tfinger.dy,
            win_w, win_h, dx_norm, dy_norm, scale, cx_px, cy_px);
        if (touch_tracker_.active_count() >= 2) {
            panning_ = false;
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
            pan_x_ += dx_norm * static_cast<double>(win_w);
            pan_y_ += dy_norm * static_cast<double>(win_h);
            return true;
        }
    }

    if (e.type == SDL_FINGERUP && !crop_mode_) {
        touch_tracker_.on_finger_up(e.tfinger.fingerId, win_w, win_h);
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
            bool is_double = (last_click_ticks_ != 0) &&
                             (now_ms - last_click_ticks_ <= 360) &&
                             (std::abs(e.button.x - last_click_x_) <= 10) &&
                             (std::abs(e.button.y - last_click_y_) <= 10);
            if (is_double) {
                // Consume the double-click so a 3rd click does NOT immediately zoom again!
                last_click_ticks_ = 0;
                if (zoom_ > 1.05) {
                    reset_zoom();
                } else {
                    zoom_at(2.2, e.button.x, e.button.y, viewport);
                }
                return true;
            }
            last_click_ticks_ = now_ms;
            last_click_x_ = e.button.x;
            last_click_y_ = e.button.y;
        }
        if (!crop_mode_ && zoom_ > 1.02) {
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
                    if (on_changed_) on_changed_();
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
                    if (on_changed_) on_changed_();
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
                    if (on_changed_) on_changed_();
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

void LightboxView::render(SDL_Renderer* r,
                          const Rect& viewport,
                          const ThemePalette& theme,
                          FontManager& fonts,
                          ThumbCache& thumbs) {
    SDL_Rect clip = viewport.to_sdl();
    SDL_RenderSetClipRect(r, &clip);

    SDL_Texture* tex = (compare_original_ && original_texture_) ? original_texture_ : display_texture_;
    if (!edit_mode_ && !compare_original_ && anim_surfaces_.size() > 1 &&
        anim_frame_idx_ < anim_textures_.size() && anim_textures_[anim_frame_idx_]) {
        tex = anim_textures_[anim_frame_idx_];
    }
    int iw = (compare_original_ && full_surface_) ? full_surface_->w : tex_w_;
    int ih = (compare_original_ && full_surface_) ? full_surface_->h : tex_h_;

    if (!tex) {
        if (const MediaKey* mk = current_media()) {
            ThumbTexture thumb = thumbs.request_texture(*mk, 300);
            if (thumb.texture) {
                tex = thumb.texture;
                iw = thumb.width;
                ih = thumb.height;
                tex_w_ = iw;
                tex_h_ = ih;
            }
        }
    }

    render_image_pass(r, viewport, theme, fonts, tex, iw, ih);
    render_edge_nav(r, viewport, theme);
    render_info_popover(r, viewport, theme, fonts);
    render_context_menu(r, theme, fonts);

    SDL_RenderSetClipRect(r, nullptr);
}

void LightboxView::render_image_pass(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme, FontManager& fonts,
                         SDL_Texture* tex, int iw, int ih) {
    if (tex) {
        Rect img_rect = compute_image_screen_rect(viewport);
        if (compare_original_ && full_surface_) {
            const int pad = 24;
            Rect inner{viewport.x + pad, viewport.y + pad,
                       std::max(1, viewport.w - pad * 2), std::max(1, viewport.h - pad * 2)};
            img_rect = ui_draw::fit_aspect(iw, ih, inner);
        }
        SDL_Rect dst = img_rect.to_sdl();
        SDL_RenderCopy(r, tex, nullptr, &dst);

        if (compare_original_) {
            const std::string tag = tr("lightbox.original");
            int tw = 0, th = 0;
            fonts.measure(tag, 13, tw, th);
            Rect pill{viewport.x + (viewport.w - tw - 20) / 2, viewport.y + 14, tw + 20, th + 10};
            ui_draw::fill_rounded_rect(r, pill, 7, theme.badge_bg);
            ui_draw::draw_rounded_rect(r, pill, 7, theme.accent);
            fonts.draw_text(r, tag, pill.x + 10, pill.y + 5, 13, theme.badge_text);
        }

        // Slideshow smooth crossfade overlay of outgoing photo
        if (fade_texture_ && fade_alpha_ > 0.01) {
            const int pad = 24;
            Rect inner{viewport.x + pad, viewport.y + pad,
                       std::max(1, viewport.w - pad * 2), std::max(1, viewport.h - pad * 2)};
            Rect fdst = ui_draw::fit_aspect(fade_w_, fade_h_, inner);
            SDL_Rect sfdst = fdst.to_sdl();
            SDL_SetTextureAlphaMod(fade_texture_,
                                   static_cast<uint8_t>(std::clamp(fade_alpha_ * 255.0, 0.0, 255.0)));
            SDL_RenderCopy(r, fade_texture_, nullptr, &sfdst);
            SDL_SetTextureAlphaMod(fade_texture_, 255);
        }

        if (crop_mode_) {
            Rect cr = compute_crop_screen_rect(img_rect);
            Color veil{8, 14, 22, 165};
            ui_draw::fill_rect(r, Rect{img_rect.x, img_rect.y, img_rect.w, cr.y - img_rect.y}, veil);
            ui_draw::fill_rect(r, Rect{img_rect.x, cr.y + cr.h, img_rect.w,
                                       (img_rect.y + img_rect.h) - (cr.y + cr.h)}, veil);
            ui_draw::fill_rect(r, Rect{img_rect.x, cr.y, cr.x - img_rect.x, cr.h}, veil);
            ui_draw::fill_rect(r, Rect{cr.x + cr.w, cr.y, (img_rect.x + img_rect.w) - (cr.x + cr.w), cr.h},
                               veil);

            Color grid_c{235, 246, 255, 110};
            ui_draw::set_color(r, grid_c);
            SDL_RenderDrawLine(r, cr.x + cr.w / 3, cr.y, cr.x + cr.w / 3, cr.y + cr.h);
            SDL_RenderDrawLine(r, cr.x + (2 * cr.w) / 3, cr.y, cr.x + (2 * cr.w) / 3, cr.y + cr.h);
            SDL_RenderDrawLine(r, cr.x, cr.y + cr.h / 3, cr.x + cr.w, cr.y + cr.h / 3);
            SDL_RenderDrawLine(r, cr.x, cr.y + (2 * cr.h) / 3, cr.x + cr.w, cr.y + (2 * cr.h) / 3);

            ui_draw::draw_rect(r, cr, theme.accent);
            ui_draw::draw_rect(r, Rect{cr.x + 1, cr.y + 1, std::max(1, cr.w - 2), std::max(1, cr.h - 2)},
                               Color{255, 255, 255, 210});

            const int hs = 10;
            const int corners[4][2] = {
                {cr.x, cr.y},
                {cr.x + cr.w, cr.y},
                {cr.x, cr.y + cr.h},
                {cr.x + cr.w, cr.y + cr.h},
            };
            for (const auto& c : corners) {
                ui_draw::fill_rounded_rect(r, Rect{c[0] - hs / 2, c[1] - hs / 2, hs, hs}, 3,
                                           theme.accent);
                ui_draw::draw_rect(r, Rect{c[0] - hs / 2, c[1] - hs / 2, hs, hs},
                                   Color{255, 255, 255, 240});
            }

            if (full_surface_) {
                int cw = std::max(1, static_cast<int>(std::lround((edit_params_.crop_x1 - edit_params_.crop_x0) * full_surface_->w)));
                int ch = std::max(1, static_cast<int>(std::lround((edit_params_.crop_y1 - edit_params_.crop_y0) * full_surface_->h)));
                std::string dim = std::to_string(cw) + " x " + std::to_string(ch);
                int dw = 0, dh = 0;
                fonts.measure(dim, 12, dw, dh);
                Rect db{cr.x + (cr.w - dw - 14) / 2, cr.y + cr.h + 8, dw + 14, dh + 6};
                if (db.y + db.h > viewport.y + viewport.h - 6) db.y = cr.y + cr.h - db.h - 8;
                ui_draw::fill_rounded_rect(r, db, 5, theme.badge_bg);
                fonts.draw_text(r, dim, db.x + 7, db.y + 3, 12, theme.badge_text);
            }
        }
    } else {
        const std::string loading = tr("lightbox.loading");
        int lw = 0, lh = 0;
        fonts.measure(loading, 15, lw, lh);
        fonts.draw_text(r, loading, viewport.x + (viewport.w - lw) / 2,
                        viewport.y + (viewport.h - lh) / 2, 15, theme.text_muted);
    }
}

void LightboxView::render_edge_nav(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme) {
    // Subtle edge prev/next buttons (hidden while cropping or in fullscreen slideshow auto-hide)
    if (!crop_mode_ && !chrome_hidden_) {
        const int bw = 44, bh = 72;
        prev_btn_rect_ = Rect{viewport.x + 16, viewport.y + (viewport.h - bh) / 2, bw, bh};
        next_btn_rect_ = Rect{viewport.x + viewport.w - bw - 16, viewport.y + (viewport.h - bh) / 2, bw, bh};

        if (index_ > 0) {
            Color bg = hover_prev_ ? theme.badge_bg : theme.badge_bg.with_alpha(95);
            ui_draw::fill_rounded_rect(r, prev_btn_rect_, 10, bg);
            int cx = prev_btn_rect_.x + bw / 2;
            int cy = prev_btn_rect_.y + bh / 2;
            ui_draw::set_color(r, hover_prev_ ? theme.accent : theme.badge_text);
            SDL_RenderDrawLine(r, cx + 6, cy - 12, cx - 6, cy);
            SDL_RenderDrawLine(r, cx - 6, cy, cx + 6, cy + 12);
            SDL_RenderDrawLine(r, cx + 5, cy - 12, cx - 7, cy);
            SDL_RenderDrawLine(r, cx - 7, cy, cx + 5, cy + 12);
        }

        if (index_ + 1 < images_.size()) {
            Color bg = hover_next_ ? theme.badge_bg : theme.badge_bg.with_alpha(95);
            ui_draw::fill_rounded_rect(r, next_btn_rect_, 10, bg);
            int cx = next_btn_rect_.x + bw / 2;
            int cy = next_btn_rect_.y + bh / 2;
            ui_draw::set_color(r, hover_next_ ? theme.accent : theme.badge_text);
            SDL_RenderDrawLine(r, cx - 6, cy - 12, cx + 6, cy);
            SDL_RenderDrawLine(r, cx + 6, cy, cx - 6, cy + 12);
            SDL_RenderDrawLine(r, cx - 5, cy - 12, cx + 7, cy);
            SDL_RenderDrawLine(r, cx + 7, cy, cx - 5, cy + 12);
        }
    } else {
        prev_btn_rect_ = Rect{};
        next_btn_rect_ = Rect{};
        hover_prev_ = false;
        hover_next_ = false;
    }
}

void LightboxView::render_info_popover(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme, FontManager& fonts) {
    // Photo Info Popover (bottom-right ocean-glass card)
    if (info_open_) {
        const MediaKey* mk = current_media();
        std::vector<std::pair<std::string, std::string>> rows;
        rows.emplace_back(tr("lightbox.info_file"), current_title());
        if (mk) {
            int64_t dt = current_exif_.date_taken_epoch > 0 ? current_exif_.date_taken_epoch : mk->mtime;
            rows.emplace_back(tr("lightbox.info_date"), format_date_human(dt));
            if (!current_exif_.camera_display().empty()) {
                rows.emplace_back(tr("lightbox.info_camera"), current_exif_.camera_display());
            }
            if (current_exif_.iso > 0 || current_exif_.f_number > 0.0 || current_exif_.focal_length > 0.0) {
                std::string shot;
                char b[32];
                if (current_exif_.focal_length > 0.0) {
                    std::snprintf(b, sizeof(b), "%.0fmm  ", current_exif_.focal_length);
                    shot += b;
                }
                if (current_exif_.f_number > 0.0) {
                    std::snprintf(b, sizeof(b), "f/%.1f  ", current_exif_.f_number);
                    shot += b;
                }
                if (current_exif_.exposure_time > 0.0) {
                    if (current_exif_.exposure_time < 0.5) {
                        std::snprintf(b, sizeof(b), "1/%.0fs  ", 1.0 / current_exif_.exposure_time);
                    } else {
                        std::snprintf(b, sizeof(b), "%.1fs  ", current_exif_.exposure_time);
                    }
                    shot += b;
                }
                if (current_exif_.iso > 0) {
                    shot += "ISO " + std::to_string(current_exif_.iso);
                }
                rows.emplace_back(tr("lightbox.info_shot"), shot);
            }
            if (full_surface_) {
                rows.emplace_back(tr("lightbox.info_size"),
                                  std::to_string(full_surface_->w) + " x " +
                                      std::to_string(full_surface_->h) + "  (" +
                                      format_file_size(mk->file_size) + ")");
            } else if (mk->file_size > 0) {
                rows.emplace_back(tr("lightbox.info_size"), format_file_size(mk->file_size));
            }
            rows.emplace_back(tr("lightbox.info_folder"),
                              path_filename_utf8(mk->file_path.parent_path()));
        }

        const int card_w = 310;
        const int row_h = 22;
        const int card_h = 24 + static_cast<int>(rows.size()) * row_h + 44;
        Rect card{viewport.x + viewport.w - card_w - 18,
                  viewport.y + viewport.h - card_h - 18, card_w, card_h};
        ui_draw::fill_rounded_rect(r, card, 10, theme.badge_bg);
        ui_draw::draw_rounded_rect(r, card, 10, theme.card_border);

        int cy = card.y + 14;
        for (const auto& [k, v] : rows) {
            fonts.draw_text(r, k, card.x + 14, cy, 12, theme.text_muted);
            fonts.draw_text_ellipsized(r, v, card.x + 80, cy, card_w - 94, 12, theme.badge_text);
            cy += row_h;
        }

        info_reveal_rect_ = Rect{card.x + 14, card.y + card.h - 36, card_w - 28, 26};
        ui_draw::fill_rounded_rect(r, info_reveal_rect_, 6,
                                   hover_info_reveal_ ? theme.accent : theme.button_bg);
        const std::string btn_txt = tr("menu.open_folder");
        int bw2 = 0, bh2 = 0;
        fonts.measure(btn_txt, 12, bw2, bh2);
        fonts.draw_text(r, btn_txt,
                        info_reveal_rect_.x + (info_reveal_rect_.w - bw2) / 2,
                        info_reveal_rect_.y + (info_reveal_rect_.h - bh2) / 2,
                        12, hover_info_reveal_ ? theme.text_on_accent : theme.text);
    } else {
        info_reveal_rect_ = Rect{};
        hover_info_reveal_ = false;
    }
}

void LightboxView::render_context_menu(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Floating Right-Click Context Menu
    if (ctx_open_ && !ctx_rows_.empty()) {
        const bool dark_theme = (theme.bg.r < 128);
        ui_draw::fill_rounded_rect(
            r, Rect{ctx_rect_.x + 2, ctx_rect_.y + 4, ctx_rect_.w, ctx_rect_.h},
            9, Color{0, 0, 0, 115});
        ui_draw::fill_rounded_rect(r, ctx_rect_, 9, theme.topbar_bg);
        ui_draw::draw_rounded_rect(r, ctx_rect_, 9, theme.card_border);

        const Color danger_fg = dark_theme ? Color{245, 115, 115, 255} : Color{195, 42, 48, 255};
        const Color danger_hover = dark_theme ? Color{195, 55, 65, 58} : Color{220, 60, 70, 34};

        for (size_t i = 0; i < ctx_rows_.size(); ++i) {
            const auto& row = ctx_rows_[i];
            if (row.separator_before) {
                int sy = row.rect.y - 5;
                ui_draw::fill_rect(r, Rect{ctx_rect_.x + 10, sy, ctx_rect_.w - 20, 1},
                                   theme.topbar_border);
            }

            const bool hovered = (static_cast<int>(i) == ctx_hover_);
            if (hovered) {
                ui_draw::fill_rounded_rect(r, row.rect, 6,
                                           row.danger ? danger_hover : theme.button_hover);
            }

            Color fg = row.danger ? danger_fg : theme.text;
            Color icon_c = row.danger
                               ? danger_fg
                               : (row.icon == IconKind::HeartFilled ? theme.accent : theme.text_muted);
            if (row.icon != IconKind::None) {
                Rect ibox{row.rect.x + 10, row.rect.y + (row.rect.h - 15) / 2, 15, 15};
                vector_icons::draw(r, row.icon, ibox, icon_c);
            }

            int tx = row.rect.x + 34;
            int max_w = (row.rect.x + row.rect.w) - tx - 10;
            int tw = 0, th = 0;
            fonts.measure(row.label, 14, tw, th);
            fonts.draw_text_ellipsized(r, row.label, tx,
                                       row.rect.y + (row.rect.h - th) / 2, max_w, 14, fg);
        }
    }
}

} // namespace kujira
