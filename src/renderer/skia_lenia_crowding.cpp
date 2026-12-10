#include "skia_lenia_crowding.hpp"

#include "skia_scene_draw_internal.hpp"
#include "vecto/core/lenia.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {

// Fine cells per coarse cell a side: a quarter kernel radius.
constexpr int kCell = core::kLeniaKernelRadius / 4;
// The largest Crowding Radius in coarse cells: the neighbourhood loop bound.
constexpr int kReach = int(core::kLeniaMaximumCrowdingRadius) * core::kLeniaKernelRadius / kCell;

// Coarse fill: the mean state A of each block of kCell x kCell fine cells.
constexpr auto kDown = R"(
  uniform shader stateImage;
  float4 main(float2 p) {
    float2 origin = floor(p) * CELL.0;
    float sum = 0.0;
    for (int y = 0; y < CELL; ++y) {
      for (int x = 0; x < CELL; ++x) {
        float4 s = stateImage.eval(origin + float2(float(x) + 0.5, float(y) + 0.5));
        sum += s.r + s.g / 1024.0;
      }
    }
    return float4(sum / (CELL.0 * CELL.0), 0.0, 0.0, 1.0);
  }
)";

// Local fill over the Crowding Radius disc, then the growth it holds back.
constexpr auto kPenalty = R"(
  uniform shader coarseImage;
  uniform shader fieldMap;
  uniform int useField;
  uniform float strength;
  uniform float radius;  // kernel radii
  uniform float floorFill;
  float4 main(float2 p) {
    float k = strength;
    float r = radius;
    if (useField != 0) {
      float4 f = fieldMap.eval(p * CELL.0);
      k = f.r;
      r = f.g;
    }
    float reach = clamp(r, MIN_RADIUS, MAX_RADIUS) * KERNEL_R.0 / CELL.0;
    float sum = 0.0;
    float count = 0.0;
    for (int dy = -REACH; dy <= REACH; ++dy) {
      for (int dx = -REACH; dx <= REACH; ++dx) {
        if (length(float2(float(dx), float(dy))) > reach) continue;
        sum += coarseImage.eval(p + float2(float(dx), float(dy))).r;
        count += 1.0;
      }
    }
    float fill = sum / max(count, 1.0);
    return float4(max(k, 0.0) * max(fill - floorFill, 0.0), 0.0, 0.0, 1.0);
  }
)";

void substitute(std::string& source, std::string_view token, const std::string& value) {
  for (auto at = source.find(token); at != std::string::npos; at = source.find(token, at + value.size())) {
    source.replace(at, token.size(), value);
  }
}

sk_sp<SkRuntimeEffect> compile(std::string source) {
  substitute(source, "KERNEL_R", std::to_string(core::kLeniaKernelRadius));
  substitute(source, "MIN_RADIUS", std::to_string(core::kLeniaMinimumCrowdingRadius));
  substitute(source, "MAX_RADIUS", std::to_string(core::kLeniaMaximumCrowdingRadius));
  substitute(source, "REACH", std::to_string(kReach));
  substitute(source, "CELL", std::to_string(kCell));
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Lenia Crowding: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

struct Runtimes final {
  sk_sp<SkRuntimeEffect> down = compile(kDown);
  sk_sp<SkRuntimeEffect> penalty = compile(kPenalty);
};

const Runtimes& runtimes() {
  static const Runtimes value;
  return value;
}

bool ensure(SkSurface& destination, sk_sp<SkSurface>& target, int width, int height, SceneDrawMetrics& metrics) {
  if (target && target->width() == width && target->height() == height) return true;
  target = destination.makeSurface(SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType));
  if (!target) return false;
  ++metrics.effect_surface_allocations;
  return true;
}

sk_sp<SkImage> draw(SkSurface& target, sk_sp<SkShader> shader, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  target.getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return target.makeImageSnapshot();
}

} // namespace

bool lenia_crowding_active(const LeniaCrowding& crowding) noexcept {
  return crowding.field || crowding.strength > 1e-9;
}

sk_sp<SkShader> lenia_crowding_penalty(SkSurface& destination, const sk_sp<SkImage>& state,
    const LeniaCrowding& crowding, LeniaCrowdingSurfaces& surfaces, SceneDrawMetrics& metrics) {
  const auto& r = runtimes();
  if (!r.down || !r.penalty || !state) return nullptr;
  const int width = (state->width() + kCell - 1) / kCell;
  const int height = (state->height() + kCell - 1) / kCell;
  if (!ensure(destination, surfaces.coarse[0], width, height, metrics) ||
      !ensure(destination, surfaces.coarse[1], width, height, metrics)) {
    return nullptr;
  }
  const SkTileMode edges = crowding.wrap ? SkTileMode::kRepeat : SkTileMode::kDecal;
  SkRuntimeEffectBuilder down(r.down);
  down.child("stateImage") = state->makeRawShader(edges, edges, SkSamplingOptions{});
  const auto coarse = draw(*surfaces.coarse[0], down.makeShader(), metrics);
  if (!coarse) return nullptr;
  SkRuntimeEffectBuilder penalty(r.penalty);
  penalty.child("coarseImage") = coarse->makeRawShader(edges, edges, SkSamplingOptions{});
  penalty.child("fieldMap") = crowding.field ? crowding.field : SkShaders::Color(SK_ColorTRANSPARENT);
  penalty.uniform("useField") = crowding.field ? 1 : 0;
  penalty.uniform("strength") = float(crowding.strength);
  penalty.uniform("radius") = float(crowding.radius);
  penalty.uniform("floorFill") = float(core::kLeniaCrowdingFloor);
  const auto result = draw(*surfaces.coarse[1], penalty.makeShader(), metrics);
  if (!result) return nullptr;
  // Fine grid pixels to coarse pixels, filtered so the penalty has no block edges.
  const auto to_coarse = SkMatrix::Scale(float(kCell), float(kCell));
  return result->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear),
      &to_coarse);
}

} // namespace vecto::renderer::detail
