#include "skia_refine_matte_segmentation.hpp"
#include "output_context.hpp"
#include "skia_offscreen_gpu.hpp"
#include "skia_refine_matte.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/application/matte_segmentation.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/work_pool.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <list>
#include <mutex>

namespace vecto::renderer {
namespace {
// Inputs are rendered at Final quality whatever the request's quality, so
// interactive and settled evaluations share one mask.
struct Key final {
  core::Uuid document, owner, effect;
  std::uint64_t revision{}, generation{};
  double frame{};
  core::Rect bounds;
  core::AffineTransform world;
  friend bool operator==(const Key&, const Key&) = default;
};
struct Entry final {
  Key key;
  core::RefineMatteSegmentationRequest request;
  core::RefineMatteSegmentationResult result;
  bool done{};
};
// The effect's newest mask, shown while a newer one is pending and reused when
// the rendered inputs did not change.
struct Latest final {
  core::Uuid owner, effect;
  std::uint64_t inputs{};
  core::RefineMatteSegmentationResult result{};
};
struct Inputs final {
  core::ResourceBudget::Lease memory;
  int width{}, height{};
  std::vector<std::uint8_t> rgb, keep, remove;
  std::optional<std::string> error;
};

std::uint64_t hash_bytes(std::uint64_t h, const std::vector<std::uint8_t>& bytes) {
  for (std::size_t i = 0; i < bytes.size(); i += 8) {
    std::uint64_t word{}; std::memcpy(&word, bytes.data() + i, std::min<std::size_t>(8, bytes.size() - i));
    h = (h ^ word) * 0xff51afd7ed558ccdULL; h ^= h >> 32;
  }
  return h;
}
std::uint8_t srgb_byte(double linear) {
  const double c = std::clamp(linear, 0., 1.);
  return std::uint8_t(std::lround(255 * (c <= .0031308 ? 12.92 * c : 1.055 * std::pow(c, 1 / 2.4) - .055)));
}

class Segmentations final {
 public:
  Segmentations(std::shared_ptr<OffscreenGpu> gpu, std::function<void(const core::Uuid&)> ready)
      : ready_(std::move(ready)), gpu_(std::move(gpu)) {}
  ~Segmentations() { work_.wait(); }
  core::RefineMatteSegmentationResult request(const core::RefineMatteSegmentationRequest& request) {
    if (!request.source || !request.hints) return {{}, 0, 0, {}, false, "Missing Refine Matte segmentation input"};
    const Key key{request.document, request.source->owner, request.effect, request.revision,
        application::matte_segmentation_generation(), request.frame, request.bounds, request.source->world_matrix};
    std::unique_lock lock(mutex_);
    const auto found = std::ranges::find_if(entries_, [&](const auto& entry) { return entry->key == key; });
    std::shared_ptr<Entry> entry;
    if (found != entries_.end()) { entry = *found; entries_.splice(entries_.begin(), entries_, found); }
    else {
      // Evicted requests are cancelled before rendering.
      while (entries_.size() >= 8) entries_.pop_back();
      entry = std::make_shared<Entry>(); entry->key = key; entry->request = request; entries_.push_front(entry);
      work_.run([this, weak = std::weak_ptr<Entry>(entry)] { complete(weak); });
    }
    if (!ready_ || request.quality == core::EvaluationQuality::final) { lock.unlock(); work_.wait(); lock.lock(); }
    if (entry->done) return entry->result;
    return pending_result(key);
  }
 private:
  // The previous mask, or before the first one an empty mask, so only the Keep
  // strokes show rather than an unsegmented solve.
  core::RefineMatteSegmentationResult pending_result(const Key& key) {
    core::RefineMatteSegmentationResult pending;
    if (const auto* latest = find_latest(key.owner, key.effect)) pending = latest->result;
    else {
      static const auto empty = std::make_shared<const std::vector<float>>(1, 0.f);
      pending.mask = empty; pending.width = pending.height = 1; pending.bounds = key.bounds;
    }
    pending.pending = true;
    return pending;
  }
  Latest* find_latest(const core::Uuid& owner, const core::Uuid& effect) {
    const auto found = std::ranges::find_if(latest_, [&](const auto& l) { return l.owner == owner && l.effect == effect; });
    return found == latest_.end() ? nullptr : &*found;
  }
  // Called with the GPU mutex held.
  Inputs render(const core::RefineMatteSegmentationRequest& request) {
    Inputs inputs;
    auto& context = gpu_->context;
    if (!context) context = make_output_context(8U * 1024 * 1024, gpu_->memory ? &*gpu_->memory : nullptr);
    if (!context) { inputs.error = "Refine Matte segmentation GPU context unavailable"; return inputs; }
    const RenderCacheScope scope(gpu_->caches);
    const auto bounds = request.bounds;
    const double scale = application::kMatteSegmentationExtent / std::max(bounds.width, bounds.height);
    inputs.width = std::clamp(int(std::ceil(bounds.width * scale)), 1, application::kMatteSegmentationExtent);
    inputs.height = std::clamp(int(std::ceil(bounds.height * scale)), 1, application::kMatteSegmentationExtent);
    const int w = inputs.width, h = inputs.height;
    const auto count = std::size_t(w) * std::size_t(h);
    if (gpu_->memory) inputs.memory = gpu_->memory->reserve(count * 5,"segmentation input pixels");
    auto readback_memory = gpu_->memory ? gpu_->memory->reserve(count * sizeof(core::HalfPixel) * 3,
        "segmentation readback") : core::ResourceBudget::Lease{};
    auto surface = SkSurfaces::RenderTarget(context.get(), skgpu::Budgeted::kYes, working_info(w, h));
    if (!surface) { inputs.error = "Refine Matte segmentation GPU surface unavailable"; return inputs; }
    auto& canvas = *surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    canvas.save(); canvas.scale(float(scale), float(scale)); canvas.translate(float(-bounds.x), float(-bounds.y));
    SceneDrawMetrics metrics;
    const auto& source = *request.source;
    if (!detail::draw_live_effect_item(canvas, source, core::EvaluationQuality::final, metrics, true) ||
        metrics.effect_surface_failures || metrics.image_surface_failures) {
      inputs.error = "Could not render the Refine Matte input"; return inputs;
    }
    canvas.restore();
    const auto& hints = *request.hints;
    const auto keep = detail::refine_matte_hint_coverage(*surface, hints, core::kRefineMatteKeepMap,
        hints.refine_matte_keep_scene, bounds, scale, source.world_matrix, w, h, metrics);
    const bool removing = hints.refine_matte_remove_scene || std::ranges::any_of(hints.parameter_maps,
        [](const auto& map) { return map.property == core::kRefineMatteRemoveMap; });
    const auto remove = removing ? detail::refine_matte_hint_coverage(*surface, hints, core::kRefineMatteRemoveMap,
        hints.refine_matte_remove_scene, bounds, scale, source.world_matrix, w, h, metrics) : nullptr;
    if (!keep || (removing && !remove)) { inputs.error = "Could not render the Refine Matte hints"; return inputs; }
    // Bounded, off-thread readbacks (<= 3 x 8 MiB) on the private context; the
    // segmenter needs CPU pixels.
    std::array<std::unique_ptr<const SkImage::AsyncReadResult>, 3> reads;
    const auto read = [&](const sk_sp<SkImage>& image, std::size_t slot) {
      image->asyncRescaleAndReadPixels(working_info(w, h), SkIRect::MakeWH(w, h), SkImage::RescaleGamma::kSrc,
          SkImage::RescaleMode::kNearest, [](void* data, std::unique_ptr<const SkImage::AsyncReadResult> result) {
            *static_cast<std::unique_ptr<const SkImage::AsyncReadResult>*>(data) = std::move(result);
          }, &reads[slot]);
    };
    read(surface->makeImageSnapshot(), 0); read(keep, 1);
    if (remove) read(remove, 2);
    context->flushAndSubmit(GrSyncCpu::kYes); context->checkAsyncWorkCompletion();
    if (!reads[0] || !reads[1] || (remove && !reads[2])) { inputs.error = "Refine Matte segmentation readback failed"; return inputs; }
    const auto pixel = [&](std::size_t slot, int x, int y) {
      std::array<std::uint16_t, 4> packed;
      std::memcpy(packed.data(), static_cast<const std::byte*>(reads[slot]->data(0)) + std::size_t(y) * reads[slot]->rowBytes(0) +
          std::size_t(x) * sizeof(packed), sizeof(packed));
      return packed;
    };
    inputs.rgb.resize(count * 3); inputs.keep.resize(count); inputs.remove.resize(count);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
      const auto i = std::size_t(y) * std::size_t(w) + std::size_t(x);
      const auto c = pixel(0, x, y);
      const double a = core::paint_half_to_float(c[3]);
      for (std::size_t k = 0; k < 3; ++k) inputs.rgb[i * 3 + k] = a > 1e-6 ? srgb_byte(core::paint_half_to_float(c[k]) / a) : 0;
      const auto coverage = [&](std::size_t slot) {
        return std::uint8_t(std::lround(255 * std::clamp(double(core::paint_half_to_float(pixel(slot, x, y)[3])), 0., 1.)));
      };
      inputs.keep[i] = coverage(1);
      inputs.remove[i] = remove ? coverage(2) : 0;
    }
    return inputs;
  }
  void complete(const std::weak_ptr<Entry>& weak) {
    const auto entry = weak.lock();
    if (!entry) return;
    {
      std::lock_guard lock(mutex_);
      const bool queued = std::ranges::find(entries_, entry) != entries_.end();
      // A newer request for the same effect supersedes an interactive one.
      const bool newer = ready_ && entry->request.quality != core::EvaluationQuality::final &&
          std::ranges::any_of(entries_, [&](const auto& other) {
            return other != entry && !other->done && other->key.owner == entry->key.owner &&
                other->key.effect == entry->key.effect;
          }) && entries_.front() != entry;
      if (!queued || newer) {
        entry->done = true; entry->result = pending_result(entry->key); entry->request = {};
        return;
      }
    }
    Inputs inputs;
    {
      std::lock_guard gpu(gpu_->mutex);
      try { inputs = render(entry->request); } catch (const std::exception& e) { inputs.error = e.what(); }
    }
    core::RefineMatteSegmentationResult result;
    std::uint64_t digest{};
    bool reused{};
    if (inputs.error) result.warning = inputs.error;
    else {
      digest = hash_bytes(hash_bytes(hash_bytes(entry->key.generation ^ 0x9e3779b97f4a7c15ULL, inputs.rgb), inputs.keep), inputs.remove);
      {
        std::lock_guard lock(mutex_);
        if (const auto* latest = find_latest(entry->key.owner, entry->key.effect); latest && latest->inputs == digest) {
          result = latest->result; reused = true;
        }
      }
      if (!reused) {
        auto segmented = application::segment_matte({inputs.width, inputs.height, inputs.rgb, inputs.keep, inputs.remove});
        result.mask = std::make_shared<const std::vector<float>>(std::move(segmented.mask));
        result.width = unsigned(inputs.width); result.height = unsigned(inputs.height);
        const double scale = application::kMatteSegmentationExtent /
            std::max(entry->key.bounds.width, entry->key.bounds.height);
        result.bounds = {entry->key.bounds.x, entry->key.bounds.y, inputs.width / scale, inputs.height / scale};
      }
    }
    bool notify{};
    {
      std::lock_guard lock(mutex_);
      entry->result = result; entry->done = true; entry->request = {};
      // A failure is reported once per revision; later edits retry.
      notify = bool(ready_) && inputs.error.has_value();
      if (!inputs.error && !reused) {
        auto* latest = find_latest(entry->key.owner, entry->key.effect);
        if (!latest) {
          if (latest_.size() >= 32) latest_.pop_back();
          latest_.push_front({entry->key.owner, entry->key.effect});
          latest = &latest_.front();
        }
        latest->inputs = digest; latest->result = result;
        notify = bool(ready_);
      }
    }
    if (notify) ready_(entry->key.owner);
  }
  std::function<void(const core::Uuid&)> ready_;
  std::shared_ptr<OffscreenGpu> gpu_;
  std::mutex mutex_;
  std::list<std::shared_ptr<Entry>> entries_;
  std::list<Latest> latest_;
  core::WorkGroup work_;
};
} // namespace

std::function<core::RefineMatteSegmentationResult(const core::RefineMatteSegmentationRequest&)>
make_refine_matte_segmentation(std::shared_ptr<OffscreenGpu> gpu, std::function<void(const core::Uuid&)> ready) {
  const auto segmentations = std::make_shared<Segmentations>(std::move(gpu), std::move(ready));
  return [segmentations](const core::RefineMatteSegmentationRequest& request) { return segmentations->request(request); };
}
} // namespace vecto::renderer
