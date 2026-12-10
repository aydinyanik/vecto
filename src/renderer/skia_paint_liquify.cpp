#include "skia_paint_liquify.hpp"
#include "skia_paint_mix_programs.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/work_pool.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vecto::renderer::paint_mix {
namespace {

using core::kPaintTileSize;
using core::PaintLiquifyTool;

// Both textures keep to this grid, so a stroke across a layer reallocates them
// a few times rather than at every tile.
constexpr std::int64_t kGrid = kPaintTileSize * 4;

SkImageInfo info(int width, int height) { return SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType); }

std::int64_t floor_to_grid(std::int64_t value) noexcept {
  return (value >= 0 ? value / kGrid : -((-value + kGrid - 1) / kGrid)) * kGrid;
}

sk_sp<SkShader> nearest_shader(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions());
}
sk_sp<SkShader> linear_shader(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
}

// The kinds kLiquifyField tells apart.
constexpr float kOffset = 0, kRadial = 1, kRotate = 2, kRestore = 3;

}  // namespace

bool LiquifyField::cover(const std::array<std::int64_t, 4>& rect) {
  const std::int64_t x0 = floor_to_grid(rect[0]), y0 = floor_to_grid(rect[1]);
  const std::int64_t x1 = floor_to_grid(rect[2]) + kGrid, y1 = floor_to_grid(rect[3]) + kGrid;
  std::int64_t left = x0, top = y0, right = x1, bottom = y1;
  if (field_) {
    left = std::min(left, corner_[0]);
    top = std::min(top, corner_[1]);
    right = std::max(right, corner_[0] + field_->width());
    bottom = std::max(bottom, corner_[1] + field_->height());
    if (left == corner_[0] && top == corner_[1] && right == corner_[0] + field_->width() && bottom == corner_[1] + field_->height())
      return true;
  }
  const auto width = right - left, height = bottom - top;
  if (std::max(width, height) > context_->maxRenderTargetSize()) return false;
  const auto grown = [&](const sk_sp<SkSurface>& old) -> sk_sp<SkSurface> {
    auto surface = SkSurfaces::RenderTarget(context_, skgpu::Budgeted::kYes, info(int(width), int(height)));
    if (!surface) return nullptr;
    auto* canvas = surface->getCanvas();
    canvas->clear(SK_ColorTRANSPARENT);
    if (old) {
      SkPaint paint;
      paint.setBlendMode(SkBlendMode::kSrc);
      canvas->drawImage(old->makeImageSnapshot(), float(corner_[0] - left), float(corner_[1] - top), SkSamplingOptions(), &paint);
    }
    return surface;
  };
  auto origin = grown(origin_), field = grown(field_);
  if (!origin || !field) return false;
  origin_ = std::move(origin);
  field_ = std::move(field);
  corner_ = {left, top};
  return true;
}

bool LiquifyField::add_origins(std::span<const core::PaintMixGpuStroke::Origin> tiles) {
  if (tiles.empty()) return true;
  std::array<std::int64_t, 4> bounds{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
  for (const auto& tile : tiles) {
    const std::int64_t ox = std::int64_t(tile.key.x) * kPaintTileSize, oy = std::int64_t(tile.key.y) * kPaintTileSize;
    bounds = {std::min(bounds[0], ox), std::min(bounds[1], oy),
              std::max(bounds[2], ox + kPaintTileSize - 1), std::max(bounds[3], oy + kPaintTileSize - 1)};
  }
  if (!cover(bounds)) return false;
  std::vector<std::vector<std::uint16_t>> halves(tiles.size());
  core::parallel_work(tiles.size(), tiles.size() * core::kPaintTilePixels, [&](std::size_t t) {
    if (!tiles[t].working) return;
    halves[t].resize(core::kPaintTilePixels * 4);
    for (std::size_t i = 0; i < halves[t].size(); ++i) halves[t][i] = core::unorm16_to_half(tiles[t].working[i]);
  });
  for (std::size_t t = 0; t < tiles.size(); ++t) {
    const auto key = tiles[t].key;
    if (!halves[t].empty()) {
      const SkPixmap pixels(info(kPaintTileSize, kPaintTileSize), halves[t].data(), std::size_t(kPaintTileSize) * 8);
      origin_->writePixels(pixels, int(std::int64_t(key.x) * kPaintTileSize - corner_[0]), int(std::int64_t(key.y) * kPaintTileSize - corner_[1]));
    }
    origin_tiles_.insert(key);
  }
  return true;
}

bool LiquifyField::warp(const LiquifyDab& dab, const sk_sp<SkImage>& coverage) {
  const auto& rect = dab.rect;
  if (!coverage || !cover({rect[0] - dab.reach, rect[1] - dab.reach, rect[2] + dab.reach, rect[3] + dab.reach})) return false;
  const auto& m = dab.axes;
  const double determinant = m[0] * m[3] - m[1] * m[2];
  if (std::abs(determinant) < 1e-12) return true;
  const std::array<double, 4> to_disc{m[3] / determinant, -m[1] / determinant, -m[2] / determinant, m[0] / determinant};
  float kind = kOffset, amount = 0;
  SkV2 offset{0, 0};
  switch (dab.tool) {
    case PaintLiquifyTool::forward_warp:
      offset = {float(-dab.travel[0]), float(-dab.travel[1])};
      break;
    case PaintLiquifyTool::push_left: {
      // Dragging up on screen pushes paint left, whatever the layer's transform.
      const double u = to_disc[0] * dab.travel[0] + to_disc[2] * dab.travel[1];
      const double v = to_disc[1] * dab.travel[0] + to_disc[3] * dab.travel[1];
      const double direction = dab.reverse ? 1.0 : -1.0;
      offset = {float(direction * (m[0] * v - m[2] * u)), float(direction * (m[1] * v - m[3] * u))};
      break;
    }
    case PaintLiquifyTool::pucker:
      kind = kRadial;
      amount = core::kPaintLiquifyPuckerRate;
      break;
    case PaintLiquifyTool::bloat:
      kind = kRadial;
      amount = -core::kPaintLiquifyPuckerRate;
      break;
    case PaintLiquifyTool::twirl:
      kind = kRotate;
      amount = dab.reverse ? core::kPaintLiquifyTwirlRate : -core::kPaintLiquifyTwirlRate;
      break;
    case PaintLiquifyTool::reconstruct:
      kind = kRestore;
      amount = core::kPaintLiquifyReconstructRate;
      break;
  }
  if (kind == kOffset && offset.x == 0 && offset.y == 0) return true;
  // The field reads itself around the dab, so that part is copied out first.
  const auto window_x0 = rect[0] - dab.reach, window_y0 = rect[1] - dab.reach;
  const int width = int(rect[2] - rect[0] + 1), height = int(rect[3] - rect[1] + 1);
  const int window_width = width + int(dab.reach) * 2, window_height = height + int(dab.reach) * 2;
  if (!before_ || before_->width() < window_width || before_->height() < window_height) {
    const auto bin = [](int v) { return (v + 127) / 128 * 128; };
    const int w = std::max(bin(window_width), before_ ? before_->width() : 0);
    const int h = std::max(bin(window_height), before_ ? before_->height() : 0);
    before_ = SkSurfaces::RenderTarget(context_, skgpu::Budgeted::kYes, info(w, h));
    if (!before_) return false;
  }
  SkPaint copy;
  copy.setBlendMode(SkBlendMode::kSrc);
  const auto source = SkIRect::MakeXYWH(int(window_x0 - corner_[0]), int(window_y0 - corner_[1]), window_width, window_height);
  before_->getCanvas()->drawImageRect(field_->makeImageSnapshot(), SkRect::Make(source), SkRect::MakeIWH(window_width, window_height),
                                      SkSamplingOptions(), &copy, SkCanvas::kStrict_SrcRectConstraint);
  SkRuntimeShaderBuilder builder(programs().liquify_field);
  const auto before = before_->makeImageSnapshot();
  builder.child("field") = nearest_shader(before);
  builder.child("filtered") = linear_shader(before);
  builder.child("coverage") = nearest_shader(coverage);
  builder.uniform("windowOffset") = SkV2{float(rect[0] - window_x0), float(rect[1] - window_y0)};
  builder.uniform("center") = SkV2{float(dab.center[0] - double(rect[0])), float(dab.center[1] - double(rect[1]))};
  builder.uniform("kind") = kind;
  builder.uniform("amount") = amount;
  builder.uniform("offset") = offset;
  builder.uniform("strength") = dab.strength;
  builder.uniform("toDisc") = SkV4{float(to_disc[0]), float(to_disc[1]), float(to_disc[2]), float(to_disc[3])};
  builder.uniform("toPixels") = SkV4{float(m[0]), float(m[1]), float(m[2]), float(m[3])};
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  const float left = float(rect[0] - corner_[0]), top = float(rect[1] - corner_[1]);
  paint.setShader(builder.makeShader()->makeWithLocalMatrix(SkMatrix::Translate(left, top)));
  field_->getCanvas()->drawRect(SkRect::MakeXYWH(left, top, float(width), float(height)), paint);
  return true;
}

sk_sp<SkShader> LiquifyField::result(const std::array<std::int64_t, 4>& rect) const {
  if (!field_) return nullptr;
  SkRuntimeShaderBuilder builder(programs().liquify_result);
  builder.child("field") = nearest_shader(field_->makeImageSnapshot());
  const auto origin = origin_->makeImageSnapshot();
  builder.child("origin") = nearest_shader(origin);
  builder.child("filtered") = linear_shader(origin);
  builder.uniform("textureOffset") = SkV2{float(rect[0] - corner_[0]), float(rect[1] - corner_[1])};
  return builder.makeShader();
}

}  // namespace vecto::renderer::paint_mix
