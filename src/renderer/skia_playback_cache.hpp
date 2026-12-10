#pragma once
#include "skia_effect_render_budget.hpp"
#include "skia_fill_pacing.hpp"
#include "skia_scene_draw.hpp"
#include "vecto/core/playback_cache.hpp"
#include "include/core/SkImage.h"
#include <array>
#include <chrono>
#include <deque>
#include <string_view>
#include <unordered_map>

class GrDirectContext;
class SkPixmap;
class SkSurface;
struct SkRect;
namespace vecto::renderer {
class PlaybackLayerBodies;
class SkiaPlaybackCache;
// Hierarchical effect addresses survive an enclosing cache hit skipping its input.
class PlaybackRenderScope final {
 public:
  // `output_frame`: a display-only output-resolution frame, retained like a canvas frame.
  PlaybackRenderScope(SkiaPlaybackCache&, core::PlaybackFrameKey, std::string view, bool output_frame = false);
  ~PlaybackRenderScope();
  // Pending GPU replay is retryable; it is neither ready nor a failed range attempt.
  void finish(sk_sp<SkImage> image, bool complete, GrDirectContext* background = nullptr, bool pending = false);
 private:
  friend class PlaybackEffect;
  // Records the frame in the cache. True when it submitted the frame's GPU work as a fill unit.
  [[nodiscard]] bool publish(sk_sp<SkImage> image, bool complete, GrDirectContext* background, bool pending);
  SkiaPlaybackCache& owner_;
  core::PlaybackFrameKey frame_;
  std::string view_;
  std::vector<unsigned> cursors_{0};
  std::vector<std::string> addresses_;
  std::vector<std::string> required_;
  bool complete_{true};
  bool budget_refused_{};  // an image was refused for room, not because it failed
  bool left_to_fill_{};    // an image stayed out of the cache by design (PlaybackEffect::leave_to_fill)
  bool output_frame_{};
  PlaybackRenderScope* previous_{};
};
// Draws of other times inside this frame (Datamosh history captures) must neither
// find nor retain this frame's positional effect addresses: their count varies
// with checkpoint state, so cached results would be served for the wrong time.
class PlaybackRenderSuspend final {
 public:
  PlaybackRenderSuspend();
  ~PlaybackRenderSuspend();
  PlaybackRenderSuspend(const PlaybackRenderSuspend&) = delete;
  PlaybackRenderSuspend& operator=(const PlaybackRenderSuspend&) = delete;
 private:
  PlaybackRenderScope* previous_{};
};
// True while the playback cache renders a frame of its range (idle fill), not the live canvas
// frame. Material artboards then draw only as large as the view needs (procedural-materials.md,
// MAT-013): the composed frame is what the cache keeps.
[[nodiscard]] bool playback_fill_render_active() noexcept;
class PlaybackEffect final {
 public:
  // An absolute address keys the image by itself, whatever effects draw it as their input.
  // `every_view`: the raster is the same at every zoom (a Material drawn at its Output Size),
  // so one image, keyed by its address alone, serves every view.
  // `window`: the part of the effect this raster holds when it is cropped to the view. The
  // view key leaves out the pan, and the crop keeps its size, so the part must be keyed.
  PlaybackEffect(int width, int height, std::string_view stable_address = {}, bool absolute = false,
                 bool every_view = false, std::string_view window = {});
  ~PlaybackEffect();
  // Active effect retention is pan-independent and needs clipped outputs too.
  [[nodiscard]] bool active() const { return scope_ != nullptr; }
  [[nodiscard]] const std::string& key() const { return key_; }
  // With `source`, a RAM hit may come back inside a larger reused upload texture: draw `*source` of it
  // (the whole image otherwise). Without it the image is always exactly the cached raster.
  [[nodiscard]] sk_sp<SkImage> find(SkRect* source = nullptr);
  void retain(sk_sp<SkImage>);
  // Drops the image this address holds (and its RAM copy), e.g. one drawn from other input.
  void discard();
  // A tiled raster retains its child dependencies instead of one whole image.
  void retain_children() { retained_ = true; }
  // This frame draws the image from outside the playback cache on purpose (a Material's canvas
  // texture). The frame is then neither cached nor reported as one the cache had no room for:
  // the range fill draws it for the cache, and what the cache already holds of it stays ready.
  void leave_to_fill();
 private:
  PlaybackRenderScope* scope_{};
  std::string key_;
  std::size_t required_start_{};
  bool retained_{};
};
// The viewport a cached frame is presented in (output frames are composited into it).
struct PlaybackPresentation final {
  core::CanvasCamera camera;
  double logical_width{}, logical_height{}, device_scale{1.0};
  std::uint32_t pixel_width{}, pixel_height{};
  const CanvasOverlay* overlay{};
  const Layer3DDrawProvider* layers{};
};
class SkiaPlaybackCache final {
 public:
  ~SkiaPlaybackCache();
  [[nodiscard]] std::string view(core::CanvasCamera, double width, double height,
      double device_scale, const CanvasOverlay*, const Layer3DDrawProvider* = nullptr) const;
  [[nodiscard]] sk_sp<SkImage> frame(const core::EvaluatedScene&, const std::string& view, GrDirectContext*,
      const PlaybackPresentation&);
  // Empty restores Canvas Zoom frames.
  void set_output_target(std::optional<PlaybackOutputTarget>);
  // `bodies` builds the 3D Layer bodies of the frames a repeatable provider's Full Frames fill draws
  // (playback_layer_bodies.hpp); without it such frames are marked incomplete.
  void idle(GrDirectContext*, SkSurface&, const core::EvaluatedScene&, core::CanvasCamera,
             double width, double height, double device_scale, const CanvasOverlay*, const Layer3DDrawProvider* = nullptr,
             PlaybackLayerBodies* bodies = nullptr);
  // The last idle() stopped at its time budget with frames still ready to render.
  [[nodiscard]] bool backlog() const { return backlog_; }
  // A fill unit (a frame or a resumable-render chunk) is still on the GPU. Its images are
  // released only once it has finished, so a canvas frame recorded before allocates on top of them.
  [[nodiscard]] bool fill_in_flight() const { return pacer_.in_flight() != 0; }
  // While set, idle() starts no render: the last canvas frame is still on the GPU, and a fill
  // frame recorded now would allocate on top of that frame's images.
  void hold_renders(bool hold) noexcept { hold_renders_ = hold; }
  // Drops the images the cache no longer holds. Without `release` (an interactive frame) their textures
  // are kept for the next idle tick or GPU reservation: freeing a dropped range is a driver call per image.
  void drain(bool release = true);
  void reset();
  // Playback presents frames back to back (see mixed_tiers_).
  void set_playing(bool playing);
 private:
  friend class PlaybackRenderScope;
  friend class PlaybackEffect;
  struct Image { mutable sk_sp<SkImage> image; };
  enum class ReadbackState { queued, running, failed, finished };
  struct Pending {
    std::string key; std::weak_ptr<const core::PlaybackCacheValue> value; std::uint64_t disk_ticket{};
    std::shared_ptr<std::atomic<ReadbackState>> state{std::make_shared<std::atomic<ReadbackState>>(ReadbackState::queued)};
    unsigned attempts{}; bool capacity_wait{};
    std::uint64_t ram_room{};
    std::chrono::steady_clock::time_point retry_after{};
  };
  std::unordered_map<std::string, core::PlaybackValue> owned_;
  std::vector<core::PlaybackValue> released_;  // dropped images an interactive frame left to free
  // Images replaced under a key a track edit reused (PlaybackCache::retain_frames), held like owned_
  // until only this renderer holds them.
  std::vector<core::PlaybackValue> superseded_;
  std::deque<Pending> readbacks_;
  bool retry_later_{};  // a render waits for RAM copies to free GPU room
  bool backlog_{};
  bool hold_renders_{};
  // A paused fill renders a frame's missing effect rasters over several short units, so a pan
  // or zoom that starts meanwhile waits for one unit, not for the whole frame.
  EffectRenderBudget fill_budget_{3 * EffectRenderBudget::kPixelsPerPass};
  const void* fill_budget_scene_{};
  std::string fill_budget_view_;
  std::shared_ptr<std::atomic<unsigned>> reads_{std::make_shared<std::atomic<unsigned>>(0)};
  std::shared_ptr<std::atomic<unsigned>> warming_{std::make_shared<std::atomic<unsigned>>(0)};
  FillGpuPacer pacer_;  // the fill's GPU work in flight (frames and resumable-render chunks)
  GrDirectContext* context_{};
  core::PlaybackFrameKey idle_context_;
  std::optional<PlaybackOutputTarget> output_;
  // Upload targets reused for effect rasters drawn from RAM without free GPU room (find() with a source).
  struct Upload { sk_sp<SkSurface> surface; std::chrono::steady_clock::time_point used; };
  std::array<Upload, 2> uploads_;
  // Playback of a range the GPU tier does not hold whole: GPU-resident stretches cost the GPU well under
  // a millisecond a frame, the driver drops to its idle clocks, and the first RAM frames after them then
  // upload at those clocks (50-90 ms at 4K). With even load, RAM-backed effect hits upload from RAM
  // through the reused slots every frame, so the per-frame GPU work stays even. Set when playback starts
  // with the GPU tier full or a RAM hit found no GPU room during playback; cleared when one did (or by reset()).
  bool playing_{}, mixed_tiers_{};
  // A RAM-backed image found no free GPU room earlier in this presented frame or idle tick (find()).
  bool gpu_tier_full_{};
  [[nodiscard]] sk_sp<SkImage> upload_backing(const std::string&, const core::PlaybackFrameKey&, SkRect* source);
  // Output frames: the last live viewport frame shows every other board paused.
  sk_sp<SkImage> backdrop_;
  std::string backdrop_view_, presented_view_;
  [[nodiscard]] std::string canvas_view(core::CanvasCamera, double width, double height,
      double device_scale, const CanvasOverlay*, const Layer3DDrawProvider*) const;
  [[nodiscard]] sk_sp<SkImage> compose(const core::EvaluatedScene&, const SkImage& board, GrDirectContext*,
      const PlaybackPresentation&) const;
  [[nodiscard]] sk_sp<SkImage> find(const std::string&, const core::PlaybackFrameKey&, SkRect* source = nullptr);
  [[nodiscard]] sk_sp<SkImage> upload(const SkPixmap&);
  [[nodiscard]] std::shared_ptr<void> reserve_gpu(std::uint64_t bytes);
  // `plain`: the image owns no MSAA attachments and needs no copy (see without_attachments).
  [[nodiscard]] bool retain(const std::string&, const core::PlaybackFrameKey&, core::PlaybackCacheKind, sk_sp<SkImage>,
      bool plain = false);
  void readback(GrDirectContext*);
  [[nodiscard]] bool backing_pending() const;
};
} // namespace vecto::renderer
