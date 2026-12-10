#include "depth_ai_focus.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>
namespace vecto::core {
namespace {
constexpr std::size_t kCachedScenes = 16;

struct CachedScene final {
  std::weak_ptr<const ImagePixels> pixels;
  AffineTransform world;
  Rect bounds;
  std::shared_ptr<const EvaluatedScene> scene;
};
} // namespace

std::optional<double> depth_ai_source_seconds(const Document& document, const ImageIntent& image, double frame) {
  if (!image.video) return 0.0;
  const auto* board = document.owning_artboard(image.id);
  const double fps = board ? board->timeline.fps : document.timeline().fps;
  if (!(fps > 0)) return std::nullopt;
  const auto sample = video_time_sample(document, image, frame / fps);
  if (!sample) return std::nullopt;
  return sample->source;
}

DepthAiFocusSample depth_ai_focus_sample(const Document& document, const FieldIntent& field, double frame,
                                         const ImagePixelResolver& images, bool wait, const ImagePixels* shown,
                                         std::stop_token stop) {
  DepthAiFocusSample result;
  result.image = field.image_reference ? document.raster.find_image(*field.image_reference) : nullptr;
  if (!result.image) return result;
  auto seconds = depth_ai_source_seconds(document, *result.image, frame);
  if (!seconds) return result;
  if (shown && shown->frame_end > shown->frame_begin) seconds = (shown->frame_begin + shown->frame_end) / 2;
  const auto key = depth_ai_analysis_key(*result.image, field.depth_ai_model);
  std::shared_ptr<const DepthAiAnalysis> analysis;
  if (result.image->video) analysis = request_depth_ai_analysis(result.image->video_source, key);
  else if (images) analysis = request_depth_ai_analysis(images(*result.image), key);
  if (!analysis) return result;
  result.pixels = analysis->pixels(*seconds, wait, DepthAiValues::distance, stop);
  if (!result.pixels) {
    const auto status = analysis->status();
    result.pending = !status.complete && status.error.empty();
  }
  return result;
}

std::shared_ptr<const EvaluatedScene> depth_ai_focus_scene(const Document& document, const DepthAiFocusSample& sample) {
  if (!sample.pixels || !sample.image) return {};
  const auto world = document.world_matrix(sample.image->id);
  if (!world) return {};
  const Rect bounds{-sample.image->width / 2, -sample.image->height / 2, sample.image->width, sample.image->height};

  static std::mutex mutex;
  static std::vector<CachedScene> cache;
  std::lock_guard lock(mutex);
  std::erase_if(cache, [](const CachedScene& entry) { return entry.pixels.expired(); });
  for (const auto& entry : cache) {
    if (entry.pixels.lock() == sample.pixels && entry.world == *world && entry.bounds == bounds) return entry.scene;
  }

  DrawItem item;
  item.owner = sample.image->id;
  item.source = sample.image->id;
  item.image_key = image_content_key(*sample.image) + "#depth-ai";
  item.image_pixels = sample.pixels;
  item.image_pending = true;  // Nothing, not the missing-image placeholder, until it is resident.
  item.local_bounds = bounds;
  item.world_matrix = *world;
  item.visual_bounds = transformed_bounds(bounds, *world);
  auto scene = std::make_shared<EvaluatedScene>();
  scene->items.push_back(std::move(item));
  if (cache.size() >= kCachedScenes) cache.erase(cache.begin());
  cache.push_back({sample.pixels, *world, bounds, scene});
  return scene;
}
} // namespace vecto::core
