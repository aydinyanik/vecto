#pragma once
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/paint_liquify.hpp"
#include "vecto/core/paint_mix_gpu.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"

#include <array>
#include <cstdint>
#include <set>
#include <span>

class GrDirectContext;

namespace vecto::renderer::paint_mix {

// One dab of Liquify, in layer pixels.
struct LiquifyDab final {
  std::array<std::int64_t, 4> rect{};  // inclusive pixels around the dab
  std::array<double, 2> center{};
  std::array<double, 4> axes{1, 0, 0, 1};  // unit disc to pixel offsets, column vectors
  std::array<double, 2> travel{};
  core::PaintLiquifyTool tool{core::PaintLiquifyTool::forward_warp};
  bool reverse{};
  float strength{1};
  std::int64_t reach{};  // paint_liquify_reach
};

// A Liquify session's textures, each one window over the layer that grows with
// the strokes: the pixels as the session began, and the displacement from each
// layer pixel to where its paint comes from. Half floats are too coarse to hold
// a long displacement, so it is stored in two parts, whole multiples of 16 pixels
// (red, green) and the rest (blue, alpha). The parts filter independently, which
// keeps filtering their sum exact. Call everything with the context held.
class LiquifyField final {
 public:
  explicit LiquifyField(GrDirectContext* context) : context_(context) {}

  [[nodiscard]] bool has_origin(core::PaintTileKey key) const { return origin_tiles_.contains(key); }
  // Adds tiles' pixels as the session began, growing the textures once for all of them.
  [[nodiscard]] bool add_origins(std::span<const core::PaintMixGpuStroke::Origin> tiles);
  // Adds one dab to the displacement. `coverage` holds its rect, with the coverage
  // inside the selection in green.
  [[nodiscard]] bool warp(const LiquifyDab& dab, const sk_sp<SkImage>& coverage);
  // The warped layer over a rect, as a shader in rect-local pixels.
  [[nodiscard]] sk_sp<SkShader> result(const std::array<std::int64_t, 4>& rect) const;

 private:
  // Grows both textures to cover the layer rect; false past the GPU's limits.
  [[nodiscard]] bool cover(const std::array<std::int64_t, 4>& rect);

  GrDirectContext* context_;
  sk_sp<SkSurface> origin_, field_, before_;
  std::array<std::int64_t, 2> corner_{};  // layer pixel of both textures' pixel (0, 0)
  std::set<core::PaintTileKey> origin_tiles_;
};

}  // namespace vecto::renderer::paint_mix
