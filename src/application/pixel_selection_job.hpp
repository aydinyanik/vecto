#pragma once
#include "vecto/application/smart_pixel_selection.hpp"
#include "vecto/core/paint_field.hpp"
#include "vecto/core/paint_fill.hpp"
#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/pixel_selection.hpp"

#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace vecto::application {
struct PixelSelectionResult final {
  core::PixelMask mask;
  std::optional<core::PaintTileMap> tiles;
  std::string error;
  std::optional<core::PaintTileMap> floating;  // lifted pixels of a transform preview
  std::shared_ptr<const core::PaintFillPreview> fill;  // Fill tool hover/click region
  // Smart Pixel Select modes: the layer image or edge map the work built (kept
  // for the next request), Magnetic Lasso's live wire, and whether AI answered.
  std::shared_ptr<const SmartSelectionImage> image;
  std::shared_ptr<const EdgeCostMap> edges;
  std::vector<core::Point> path;
  bool ai{};
  std::optional<core::PaintFieldGrid> field;  // Refine Edge: the Mask and Paint Field outputs
};

// Sample All Layers / Reference Layers for Pixel Select: the rendered pixels over
// a domain, rendered on the first worker that asks and kept while the sampled
// artwork is unchanged. A canceled render keeps nothing.
class SampledPixels final {
 public:
  SampledPixels(std::shared_ptr<const core::PaintBackdrop> backdrop, core::PixelRect domain)
      : backdrop_(std::move(backdrop)), domain_(domain) {}
  [[nodiscard]] std::shared_ptr<const core::PaintTileMap> tiles(std::stop_token stop) const {
    const std::scoped_lock lock(mutex_);
    if (!tiles_) tiles_ = std::make_shared<const core::PaintTileMap>(core::backdrop_paint_tiles(*backdrop_, domain_, stop));
    return tiles_;
  }
  // `source` reading these pixels instead of its own; its own when there is no sample.
  [[nodiscard]] static core::PaintLayerIntent read(const core::PaintLayerIntent& source, const SampledPixels* sample,
                                                   std::stop_token stop) {
    if (!sample) return source;
    auto layer = source;
    layer.tiles = *sample->tiles(stop);
    layer.indexed.reset();
    return layer;
  }

 private:
  std::shared_ptr<const core::PaintBackdrop> backdrop_;
  core::PixelRect domain_;
  mutable std::mutex mutex_;
  mutable std::shared_ptr<const core::PaintTileMap> tiles_;
};

// One lazy CPU worker, one replaceable request, no document/UI references. Masks
// and source tiles are immutable snapshots. Only complete latest results publish.
class PixelSelectionJob final {
 public:
  using Work = std::function<PixelSelectionResult(std::stop_token)>;
  ~PixelSelectionJob();
  void request(Work);
  void cancel();
  [[nodiscard]] std::optional<PixelSelectionResult> poll();
  [[nodiscard]] bool busy() const;
 private:
  void run(std::stop_token);
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  Work pending_;
  std::optional<PixelSelectionResult> ready_;
  std::stop_source cancellation_;
  std::uint64_t generation_{};
  bool busy_{};
  std::jthread worker_; // joins before synchronization members are destroyed
};
} // namespace vecto::application
