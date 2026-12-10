#pragma once

#include "vecto/core/morphology.hpp"

#include "include/core/SkRefCnt.h"

#include <array>

class SkImage;
class SkShader;
class SkSurface;

namespace vecto::renderer {
struct SceneDrawMetrics;

namespace detail {
// Extrema pyramid of one image: level 0 is the image, each level halves it with the
// erosion (minimum) or dilation (maximum) combine. One pyramid serves many queries.
struct MorphologyPyramid {
  std::array<sk_sp<SkImage>, 16> levels{};
  int last{};
};
// A footprint query. Non-null rings select the banded light variant: one
// traversal weights each footprint sample by its ring band, a rings->width()-pixel
// image of band responses (red) and outward maxima (green), mixed toward 1 by the
// falloff shader (percent in red). A non-null fringe shader (percent in red) then
// spreads red, green and blue to radii scaled by 1+fringe, 1 and 1-fringe; alpha
// follows the largest. Weights never apply to the start value.
struct NeighborhoodKernel {
  bool erode{};
  bool alpha_only{true};
  bool smooth{};
  core::MorphologyNeighborhood shape{core::MorphologyNeighborhood::circle};
  sk_sp<SkShader> angle{};
  int angle_steps{1};
  sk_sp<SkShader> aspect{};
  int aspect_steps{1};
  sk_sp<SkImage> rings{};
  sk_sp<SkShader> falloff{};
  sk_sp<SkShader> fringe{};
};
[[nodiscard]] bool build_morphology_pyramid(SkSurface& target, const sk_sp<SkImage>& image, bool erode,
    bool alpha_only, MorphologyPyramid& pyramid, SceneDrawMetrics& metrics);
// Combines source (the start value at each pixel) with the pyramid's footprint
// extremum at the signed per-pixel radius; pixels of the other sign are transparent.
[[nodiscard]] sk_sp<SkImage> query_morphology_neighborhood(SkSurface& target, const MorphologyPyramid& pyramid,
    const sk_sp<SkImage>& source, const sk_sp<SkShader>& radius, const NeighborhoodKernel& kernel,
    SceneDrawMetrics& metrics);
// Circular alpha morphology in effect-raster pixels. Radius may vary per pixel;
// erosion uses transparent coverage outside the input, just like dilation.
[[nodiscard]] sk_sp<SkImage> spread_light_alpha(
    SkSurface& target, const sk_sp<SkImage>& input,
     const sk_sp<SkShader>& radius, bool erode, SceneDrawMetrics& metrics);
// Shares the light-spread extrema pyramid for shaped alpha/RGBA morphology. A
// non-null angle shader rotates the footprint per pixel (degrees in red); Smooth
// blends between angle_steps footprint angles per symmetry period. A non-null
// aspect shader squashes one footprint axis per pixel (percent in red); Smooth
// blends between aspect_steps squash amounts.
[[nodiscard]] bool draw_neighborhood_morphology(
    SkSurface& output, const sk_sp<SkImage>& input, const sk_sp<SkShader>& distance,
    const sk_sp<SkShader>& angle, int angle_steps,
    const sk_sp<SkShader>& aspect, int aspect_steps,
    const core::MorphologySettings& settings, double minimum, double maximum,
    SceneDrawMetrics& metrics);
}  // namespace detail
}  // namespace vecto::renderer
