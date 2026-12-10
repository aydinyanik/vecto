#include "skia_resampling.hpp"
#include "skia_corner_pin.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace vecto::renderer::detail {
sk_sp<SkRuntimeEffect> lanczos_effect() {
  static const sk_sp<SkRuntimeEffect> effect = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader image;
      float lanczos(float x) {
        x = abs(x);
        if (x < 1e-4) return 1;
        if (x >= 3) return 0;
        float p = 3.14159265 * x;
        return 3 * sin(p) * sin(p / 3) / (p * p);
      }
      half4 main(float2 p) {
        float2 base = floor(p - 0.5) + 0.5;
        float2 f = p - base;
        half4 sum = half4(0);
        float total = 0;
        // Separable weights: six per axis, not one per tap.
        float wx[6];
        for (int i = 0; i < 6; ++i) wx[i] = lanczos(float(i - 2) - f.x);
        for (int j = -2; j <= 3; ++j) {
          float wy = lanczos(float(j) - f.y);
          for (int i = -2; i <= 3; ++i) {
            float w = wx[i + 2] * wy;
            sum += image.eval(base + float2(float(i), float(j))) * half(w);
            total += w;
          }
        }
        return sum / half(total);
      })"));
    return compiled.effect;
  }();
  return effect;
}

sk_sp<SkShader> resampled_image_shader(const sk_sp<SkImage>& image, core::PaintResampling mode, SkTileMode tile) {
  if (!image) return nullptr;
  switch (mode) {
    case core::PaintResampling::nearest: return image->makeShader(tile, tile, SkSamplingOptions(SkFilterMode::kNearest));
    case core::PaintResampling::bicubic: return image->makeShader(tile, tile, SkSamplingOptions(SkCubicResampler::Mitchell()));
    case core::PaintResampling::catmull_rom:
      return image->makeShader(tile, tile, SkSamplingOptions(SkCubicResampler::CatmullRom()));
    case core::PaintResampling::lanczos: {
      const auto effect = lanczos_effect();
      if (!effect) break;
      SkRuntimeShaderBuilder builder(effect);
      builder.child("image") = image->makeShader(tile, tile, SkSamplingOptions(SkFilterMode::kNearest));
      return builder.makeShader();
    }
    case core::PaintResampling::bilinear: break;
  }
  return image->makeShader(tile, tile, SkSamplingOptions(SkFilterMode::kLinear));
}

namespace {
// Matches the Corner Pin limit: beyond it the budget, not the enlargement, decides.
constexpr double kTransformMaxMagnification = 16;

double stage_magnification(const core::EvaluatedEffect& fx) {
  const auto& t = fx.transform;
  // Nearest enlarges the raster's own texels: denser input would hide the hard pixels.
  if (t.resampling == core::PaintResampling::nearest) return 1;
  double x = std::abs(t.scale_x), y = t.uniform_scale ? x : std::abs(t.scale_y);
  for (const auto& map : fx.parameter_maps) {
    if (map.property == "transform.scale_x") { x = std::max(x, map.support); if (t.uniform_scale) y = x; }
    if (map.property == "transform.scale_y" && !t.uniform_scale) y = std::max(y, map.support);
  }
  return std::max(x, y);
}
} // namespace

double transform_raster_scale(const core::DrawItem& item, core::Rect bounds, double scale) {
  double magnification = 1;
  core::EvaluatedEffect scratch;
  for (const auto& style : item.style_program) {
    // The largest product of consecutive stage scales reaching the stack's end: the shared
    // raster holds the input of the stage that enlarges most (as chained Corner Pins compose).
    double enlarged = 1;
    const auto walk = [&](auto&& self, std::optional<core::Uuid> parent, core::FxPass pass) -> void {
      for (const auto* fx : core::fx_scope_children(style.effects, parent, pass)) {
        if (!fx->enabled || !core::has_effect_opacity(*fx)) continue;
        if (fx->type == core::EffectType::fx_graph) {
          // FX Graph steps in schedule order, as a chain would run them.
          if (fx->group_opacity <= 0 || !fx->fx_graph) continue;
          for (const auto& step : fx->fx_graph->steps) {
            const auto* member = core::fx_graph_step_effect(style.effects, step);
            if (member && member->type == core::EffectType::transform && member->enabled && core::has_effect_opacity(*member))
              enlarged = std::min(std::max(enlarged, 1.) * stage_magnification(core::pass_view(*member, step.path, scratch)),
                                  kTransformMaxMagnification);
          }
          continue;
        }
        if (fx->type == core::EffectType::group) {
          if (fx->group_opacity <= 0) continue;
          // Only Accumulate passes compound; From Source restarts each pass from the input.
          const auto passes = core::fx_repeat_passes(*fx);
          if (passes <= 1) { self(self, fx->effect, pass); continue; }
          const auto counted = fx->repeat.mode == core::RepeatMode::accumulate ? passes : 1U;
          for (std::uint32_t index = 0; index < counted; ++index)
            self(self, fx->effect, core::enter_fx_pass(pass, index, passes));
        } else if (fx->type == core::EffectType::transform) {
          const auto& stage = pass.path ? core::pass_view(*fx, pass.path, scratch) : *fx;
          enlarged = std::min(std::max(enlarged, 1.) * stage_magnification(stage), kTransformMaxMagnification);
        }
      }
    };
    walk(walk, std::nullopt, core::FxPass{});
    magnification = std::max(magnification, enlarged);
  }
  if (magnification <= 1) return scale;
  const double pixels = std::max(1., bounds.width * bounds.height * scale * scale);
  return scale * std::clamp(std::sqrt(kCornerPinRasterBudget / pixels), 1., magnification);
}
} // namespace vecto::renderer::detail
