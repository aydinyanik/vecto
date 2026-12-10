// A Gaussian Splat capture shown without its deleted points (gaussian-splats.md section 12).
// The decoded capture is immutable and shared, so deleting makes a second packed capture that
// holds the kept splats; the renderer, emitters and meshing read it like any decoded capture.
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/splat_point_mask.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

struct Shown final {
  std::weak_ptr<const GaussianSplatSource> capture;
  std::uint64_t digest{};
  std::weak_ptr<const GaussianSplatSource> result;
};

// Copies the kept splats' `words` words each.
void keep(const std::vector<std::uint32_t>& from, std::vector<std::uint32_t>& to, std::size_t words,
    const SplatPointMask& deleted, std::size_t count, std::size_t kept) {
  if (words == 0 || from.size() != count * words) return;
  to.resize(kept * words);
  std::size_t slot{};
  for (std::size_t index = 0; index < count; ++index) {
    if (deleted.test(index)) continue;
    std::copy_n(from.begin() + static_cast<std::ptrdiff_t>(index * words), words,
        to.begin() + static_cast<std::ptrdiff_t>(slot * words));
    ++slot;
  }
}

}  // namespace

std::shared_ptr<const GaussianSplatSource> without_deleted_splats(std::shared_ptr<const GaussianSplatSource> capture,
    const SplatPointMask& deleted) {
  if (!capture) return capture;
  // An already filtered capture is filtered again from the file's own splats.
  if (capture->origin) capture = capture->origin;
  if (deleted.empty() || deleted.count() != capture->count) return capture;

  // The same capture and mask give the same object: hydration compares pointers.
  static std::mutex guard;
  static std::vector<Shown> shown;
  const std::scoped_lock lock(guard);
  std::erase_if(shown, [](const Shown& entry) { return entry.capture.expired() || entry.result.expired(); });
  for (const auto& entry : shown) {
    if (entry.digest == deleted.digest() && entry.capture.lock() == capture) {
      if (auto result = entry.result.lock()) return result;
    }
  }

  const std::size_t count = capture->count;
  const std::size_t kept = count - deleted.deleted();
  auto result = std::make_shared<GaussianSplatSource>();
  char suffix[24]{};
  std::snprintf(suffix, sizeof(suffix), "-%016llx", static_cast<unsigned long long>(deleted.digest()));
  result->fingerprint = capture->fingerprint + suffix;
  result->count = kept;
  result->sh_degree = capture->sh_degree;
  result->lobes = capture->lobes;
  result->antialiased = capture->antialiased;
  result->color_space = capture->color_space;
  result->median_luminance_srgb = capture->median_luminance_srgb;
  result->median_luminance_linear = capture->median_luminance_linear;
  // Placement and the crop box stay where they were: the robust bounds are the file's.
  result->robust = capture->robust;
  result->origin = capture;

  keep(capture->base, result->base, kSplatBaseWords, deleted, count, kept);
  keep(capture->rest, result->rest, splat_rest_words(capture->sh_degree), deleted, count, kept);
  keep(capture->lobe_words, result->lobe_words, capture->lobes * kSplatLobeWords, deleted, count, kept);
  keep(capture->normals, result->normals, 1, deleted, count, kept);

  if (kept == 0) {
    result->bounds = capture->bounds;
  } else {
    for (std::size_t axis = 0; axis < 3; ++axis) {
      result->bounds.minimum[axis] = result->bounds.maximum[axis] = splat_at(*result, 0).centre[axis];
    }
    for (std::size_t index = 1; index < kept; ++index) {
      const auto centre = splat_at(*result, index).centre;
      for (std::size_t axis = 0; axis < 3; ++axis) {
        result->bounds.minimum[axis] = std::min(result->bounds.minimum[axis], centre[axis]);
        result->bounds.maximum[axis] = std::max(result->bounds.maximum[axis], centre[axis]);
      }
    }
  }

  shown.push_back({capture, deleted.digest(), result});
  return result;
}

}  // namespace vecto::core
