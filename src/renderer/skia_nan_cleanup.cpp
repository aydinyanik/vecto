#include "skia_nan_cleanup.hpp"
#include "skia_deflicker.hpp"
#include "skia_scene_draw.hpp"
#include "skia_temporal_raster_cache.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// A defect is any channel that is NaN or Inf. Ordered comparisons are false for NaN,
// so the test needs no isnan(); every finite half or float passes it.
constexpr char kDefectSksl[] = R"(
  bool defect(float4 c) {
    const float limit = 3.0e38;
    return !(abs(c.r) <= limit && abs(c.g) <= limit && abs(c.b) <= limit && abs(c.a) <= limit);
  }
)";

// Pull: each coarser pixel averages the visible valid pixels of its 2x2 footprint, so a
// defect at the artwork's edge is not filled half transparent from the empty area around
// it. A footprint of only transparent valid pixels stays transparent; one without any
// valid pixel stays NaN, so the next level keeps looking farther out.
constexpr char kPullSksl[] = R"(
  uniform shader image;
  uniform float2 size;
  uniform float empty;
  half4 main(float2 p) {
    float2 base = floor(p) * 2.0 + 0.5;
    float4 sum = float4(0);
    float count = 0;
    bool transparent = false;
    for (int j = 0; j < 2; ++j) {
      for (int i = 0; i < 2; ++i) {
        float2 q = base + float2(float(i), float(j));
        if (q.x > size.x || q.y > size.y) continue;
        float4 c = float4(image.eval(q));
        if (defect(c)) continue;
        if (c.a <= 0.0001) {
          transparent = true;
          continue;
        }
        sum += c;
        count += 1;
      }
    }
    if (count > 0) return half4(sum / count);
    return transparent ? half4(0) : half4(empty);
  }
)";

// Push: a pixel without a valid value takes the smooth (bilinear) value of the filled
// level below it, so a hole of any size closes from its surrounding colors.
constexpr char kPushSksl[] = R"(
  uniform shader level;
  uniform shader coarse;
  half4 main(float2 p) {
    float4 c = float4(level.eval(p));
    return defect(c) ? coarse.eval(p) : half4(c);
  }
)";

// The stage output: valid pixels pass unchanged; defects are highlighted or repaired.
constexpr char kRepairSksl[] = R"(
  uniform shader source;
  uniform shader fill;
  uniform shader earlier;
  uniform shader later;
  uniform int method;
  uniform int highlight;
  uniform int hasPrevious;
  uniform int hasNext;
  uniform float4 color;
  half4 main(float2 p) {
    float4 c = float4(source.eval(p));
    if (!defect(c)) return half4(c);
    if (highlight == 1) return half4(1, 0, 1, 1);
    if (method == 2) return half4(color.rgb * color.a, color.a);
    if (method == 1) {
      if (hasPrevious == 1) {
        float4 a = float4(earlier.eval(p));
        if (!defect(a)) return half4(a);
      }
      if (hasNext == 1) {
        float4 b = float4(later.eval(p));
        if (!defect(b)) return half4(b);
      }
    }
    return fill.eval(p);
  }
)";

sk_sp<SkRuntimeEffect> compile(const char* body) {
  const std::string source = std::string(kDefectSksl) + body;
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "NaN Cleanup: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

struct Programs final {
  sk_sp<SkRuntimeEffect> pull = compile(kPullSksl);
  sk_sp<SkRuntimeEffect> push = compile(kPushSksl);
  sk_sp<SkRuntimeEffect> repair = compile(kRepairSksl);
  [[nodiscard]] bool valid() const noexcept { return pull && push && repair; }
};

const Programs& programs() {
  static const Programs value;
  return value;
}

// Exact texels: a defect must never blend into its neighbours before it is found.
sk_sp<SkShader> nearest(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kNearest)) : nullptr;
}

// A filled coarser level drawn at the finer level's pixel size.
sk_sp<SkShader> smooth_coarse(const sk_sp<SkImage>& image) {
  const auto matrix = SkMatrix::Scale(2, 2);
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear), &matrix);
}

sk_sp<SkImage> render(SkSurface& target, int width, int height, const sk_sp<SkShader>& shader,
    SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(shader);
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

// Push-pull fill of every defect from the valid pixels around it.
sk_sp<SkShader> neighbor_fill(SkSurface& target, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  const auto& run = programs();
  constexpr std::size_t kMaxLevels = 16;
  std::vector<sk_sp<SkImage>> levels{input};
  while (levels.size() < kMaxLevels && (levels.back()->width() > 1 || levels.back()->height() > 1)) {
    const auto& finer = levels.back();
    SkRuntimeShaderBuilder pull(run.pull);
    pull.child("image") = nearest(finer);
    pull.uniform("size") = SkV2{float(finer->width()), float(finer->height())};
    pull.uniform("empty") = std::numeric_limits<float>::quiet_NaN();
    auto coarser = render(target, (finer->width() + 1) / 2, (finer->height() + 1) / 2, pull.makeShader(), metrics);
    if (!coarser) return nullptr;
    levels.push_back(std::move(coarser));
  }
  // The coarsest level of an image without any valid pixel is transparent.
  sk_sp<SkShader> coarse = SkShaders::Color(SkColors::kTransparent, nullptr);
  for (auto level = levels.size(); level-- > 1;) {
    SkRuntimeShaderBuilder push(run.push);
    push.child("level") = nearest(levels[level]);
    push.child("coarse") = coarse;
    auto filled = render(target, levels[level]->width(), levels[level]->height(), push.makeShader(), metrics);
    if (!filled) return nullptr;
    coarse = smooth_coarse(filled);
  }
  return coarse;
}

// The first enabled FX of the item reads the decoded image itself.
bool reads_decoded_image(const core::DrawItem& item, const core::EvaluatedEffect& effect) {
  if (item.filter_input || !item.image_pixels) return false;
  for (const auto& style : item.style_program) {
    for (const auto& other : style.effects) {
      if (other.effect == effect.effect && other.tag == effect.tag) return true;
      if (other.enabled) return false;
    }
  }
  return false;
}

// The same pixel of an adjacent frame in this stage's raster, retained while it stays near.
sk_sp<SkImage> adjacent_frame(SkSurface& target, const core::EvaluatedEffect& effect, int offset,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  for (const auto& sample : effect.temporal_samples) {
    if (!sample.source.item || std::abs(sample.frame - effect.temporal_frame - double(offset)) > 1e-6) continue;
    const auto identity = "nan_cleanup/" + domain_identity(bounds, scale, quality, sample.source.to_owner, false);
    if (const auto hit = find_temporal_rasters(*target.getCanvas(), identity, sample.source.item);
        hit && hit->size() == 1) {
      return hit->front();
    }
    auto frame = draw_frame(target, *sample.source.item, sample.source.to_owner, bounds, scale, quality, input, metrics);
    if (frame) store_temporal_rasters(*target.getCanvas(), identity, sample.source.item, {frame});
    return frame;
  }
  return nullptr;
}
} // namespace

sk_sp<SkShader> nan_cleanup_shader(SkSurface& target, const core::DrawItem& item, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  const auto& run = programs();
  if (!input || !run.valid()) return nullptr;
  // A frame the decoder found clean has nothing to repair.
  if (reads_decoded_image(item, effect) && item.image_pixels->nonfinite_pixels == 0) return nearest(input);
  const auto& settings = effect.nan_cleanup;
  const bool frames = settings.method == core::NanCleanupMethod::frames;
  sk_sp<SkImage> previous, next;
  if (frames) {
    previous = adjacent_frame(target, effect, -1, bounds, scale, quality, input, metrics);
    next = adjacent_frame(target, effect, 1, bounds, scale, quality, input, metrics);
  }
  sk_sp<SkShader> fill = SkShaders::Color(SkColors::kTransparent, nullptr);
  if (settings.method != core::NanCleanupMethod::color && !settings.highlight) {
    fill = neighbor_fill(target, input, metrics);
    if (!fill) return nullptr;
  }
  const auto color = working_color(settings.color);
  SkRuntimeShaderBuilder repair(run.repair);
  repair.child("source") = nearest(input);
  repair.child("fill") = fill;
  repair.child("earlier") = previous ? nearest(previous) : fill;
  repair.child("later") = next ? nearest(next) : fill;
  repair.uniform("method") = static_cast<int>(settings.method);
  repair.uniform("highlight") = settings.highlight ? 1 : 0;
  repair.uniform("hasPrevious") = previous ? 1 : 0;
  repair.uniform("hasNext") = next ? 1 : 0;
  repair.uniform("color") = SkV4{color.fR, color.fG, color.fB, color.fA};
  return repair.makeShader();
}
} // namespace vecto::renderer::detail
