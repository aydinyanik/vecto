#include "vecto/core/data_table_store.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/image_limits.hpp"
#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::core {
void RectangleEvaluator::publish_image(const Document& document, std::string key,
                                       std::shared_ptr<const ImagePixels> pixels) {
  const std::pair<std::string, std::shared_ptr<const ImagePixels>> item{std::move(key), std::move(pixels)};
  publish_images(document, std::span(&item, 1));
}
void RectangleEvaluator::publish_images(
    const Document& document,
    std::span<const std::pair<std::string, std::shared_ptr<const ImagePixels>>> items) {
  // A batch looks up document images by content key; one image scans them as before.
  const bool indexed = items.size() > 1;
  std::unordered_map<std::string, std::vector<const ImageIntent*>> images_by_key;
  if (indexed)
    for (const auto& image : document.raster.images()) images_by_key[image_source_key(image)].push_back(&image);
  std::optional<std::unordered_set<std::string>> displayed_keys;
  const auto displayed = [&](const std::string& key) {
    if (!indexed) {
      return std::ranges::any_of(document.raster.images(), [&](const ImageIntent& image) {
        return !image_pass_deferred(document, image) && image_source_key(image) == key; });
    }
    if (!displayed_keys) {
      displayed_keys.emplace();
      for (const auto& [content, images] : images_by_key)
        if (std::ranges::any_of(images, [&](const ImageIntent* image) { return !image_pass_deferred(document, *image); }))
          displayed_keys->insert(content);
    }
    return displayed_keys->contains(key);
  };
  const auto budget = image_limits::decoded_budget();
  std::size_t total = 0;  // Bytes of every published image, kept current below.
  for (const auto& [existing, value] : image_pixels_) total += image_pixel_bytes(*value);
  for (const auto& [key, pixels] : items) {
    if (pixels && !pixels->half_rgba.empty() &&
        (!pixels->width || !pixels->height || pixels->width > image_limits::dimension || pixels->height > image_limits::dimension ||
         pixels->half_rgba.size() != static_cast<std::size_t>(pixels->width)*pixels->height))
      throw std::runtime_error("Invalid evaluated image dimensions");
    std::size_t bytes = (pixels ? image_pixel_bytes(*pixels) : 0) + total;
    if (const auto replaced = image_pixels_.find(key); replaced != image_pixels_.end())
      bytes -= image_pixel_bytes(*replaced->second);
    // Bounded admission: over budget, pixels that no image displays give way (hidden render passes
    // decode again once shown); never evict a displayed revision while painting.
    if (bytes > budget)
      for (auto it = image_pixels_.begin(); bytes > budget && it != image_pixels_.end();) {
        if (it->first == key || displayed(it->first)) { ++it; continue; }
        bytes -= image_pixel_bytes(*it->second);
        it = image_pixels_.erase(it);
      }
    if (bytes > budget)
      throw std::runtime_error("Image CPU cache limit (" + image_limits::budget_text(budget) + ") reached");
    invalidate_playback_cache();
    // Retained delayed sources capture pixel pointers without an authored revision change.
    time_offset_cache_.reset();
    if (pixels) image_pixels_[key] = pixels;
    else image_pixels_.erase(key);
    total = bytes;
    appearance_probe_cache_.reset();
    for (const auto& effector : document.effectors())
      if (effector.kind == EffectorKind::sampler) pending_text_invalidations_.push_back(effector.id);
    const auto published = [&](const ImageIntent& image) {
      pending_text_invalidations_.push_back(image.id);
      if (animation_document_)
        if (auto* sampled = animation_document_->mutable_find<ImageIntent>(image.id)) {
          sampled->video_source = image.video_source;
          sampled->gltf_source = image.gltf_source;
          sampled->recording_source = image.recording_source;
        }
    };
    if (indexed) {
      if (const auto found = images_by_key.find(key); found != images_by_key.end())
        for (const auto* image : found->second) published(*image);
    } else {
      for (const auto& image : document.raster.images())
        if (image_source_key(image) == key) published(image);
    }
  }
}
void RectangleEvaluator::video_frame_ready(const Document& document, const Uuid& image) {
  // Decoding fills a disposable frame, not a new source revision. Completed
  // timeline frames remain valid; pending previews were never retained.
  pending_text_invalidations_.push_back(image);
  appearance_probe_cache_.reset();
  for (const auto& effector : document.effectors())
    if (effector.kind == EffectorKind::sampler) pending_text_invalidations_.push_back(effector.id);
  // Temporal history samples (Video Denoise neighbours, Temporal Shift) may
  // have captured the same pending frame; re-evaluating it must see the decode.
  if (echo_evaluator_) echo_evaluator_->video_frame_ready(document, image);
}
std::shared_ptr<const ImagePixels> RectangleEvaluator::image_pixels(const ImageIntent& image) const {
  // A file chosen by a Data Source lives in the session's image cache (data-sources.md 6.4).
  if (!image.data_file.empty()) {
    const auto chosen = data_tables_ ? data_tables_->image(image.data_file) : nullptr;
    return chosen ? chosen->pixels : nullptr;
  }
  const auto it = image_pixels_.find(image_source_key(image));
  return it == image_pixels_.end() ? nullptr : it->second;
}
} // namespace vecto::core
