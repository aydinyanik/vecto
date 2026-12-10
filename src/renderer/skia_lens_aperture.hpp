#pragma once
// Lens Blur's aperture kernels.
//
// A kernel is a taps x taps image whose cells hold the aperture's light integrated over each
// cell's whole area (RGB per channel, so chromatic apertures stay possible), plus a 1x1 image
// holding the mean cell weight. A gather divides each cell by mean * taps^2, so every channel
// conserves energy independently. Kernels are cached per GPU backend.

#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"

#include <cstdint>
#include <optional>
#include <vector>

class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
enum class EvaluationQuality : std::uint8_t;
}  // namespace vecto::core

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

struct LensAperture final {
  sk_sp<SkImage> weights, mean;
  // The whole 2 x 2 reduction chain of the energy capture, full size first (the Depth of
  // Field FX resamples its Artwork kernels from it).
  std::vector<sk_sp<SkImage>> levels;
};

// Lens Blur's aperture: its artwork capture (or the default disc), with rim, reduced on the GPU
// to taps x taps area-integrated cells. Aperture RGB is optical energy: transparent and opaque
// black both contribute zero. An image wired in an FX Graph (`wired`) is fitted into the
// aperture instead of the artwork; it is not cached.
[[nodiscard]] std::optional<LensAperture> lens_aperture(SkSurface& factory, const core::EvaluatedEffect& effect,
                                                        int taps, core::EvaluationQuality quality,
                                                        SceneDrawMetrics& metrics, const sk_sp<SkImage>& wired = {});

// Drops the aperture cache (the effect cache's reset).
void clear_lens_aperture_cache() noexcept;

}  // namespace detail
}  // namespace vecto::renderer
