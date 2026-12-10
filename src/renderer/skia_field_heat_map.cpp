#include "skia_field_heat_map.hpp"
#include "skia_curvature_parameter.hpp"
#include "skia_growth_solver.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "../evaluation/field_heat_map.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <cstdio>

namespace vecto::renderer {
namespace {
// A per-pixel GPU Field program, kept with any rasterized Fields by maximum.
const sk_sp<SkRuntimeEffect>& tint_runtime() {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader field; uniform shader raster; uniform float2 origin; uniform float4 tint;
      half4 main(float2 p) {
        float a = max(float(field.eval(p - origin).r), float(raster.eval(p).a)) * tint.a;
        return half4(tint.rgb * a, a);
      }
    )"));
    if (!result.effect) std::fprintf(stderr, "Field heat map shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  return effect;
}
}  // namespace

struct FieldHeatMapOverlay::Data final {
  core::Rect bounds;
  sk_sp<SkImage> image;
  std::shared_ptr<const core::EvaluatedCurvatureParameter> curvature;
  std::shared_ptr<const core::EvaluatedGrowthParameter> growth;
  core::EvaluatedEffect growth_effect;  // What the solver prepares; holds `growth`.
};
FieldHeatMapOverlay::FieldHeatMapOverlay(const core::FieldHeatMap& map) {
  auto data = std::make_shared<Data>(); data->bounds = map.world_bounds; data->curvature = map.curvature;
  data->growth = map.growth;
  if (map.growth) {
    core::EvaluatedEffect::ParameterMap parameter;
    parameter.growth = map.growth;
    data->growth_effect.parameter_maps.push_back(std::move(parameter));
  }
  if (map.width && map.height && map.alpha.size() == std::size_t(map.width) * map.height) {
    const auto info = SkImageInfo::MakeA8(int(map.width), int(map.height));
    data->image = SkImages::RasterFromData(info, SkData::MakeWithCopy(map.alpha.data(), map.alpha.size()), map.width);
  }
  data_ = std::move(data);
}
core::Rect FieldHeatMapOverlay::world_bounds() const noexcept { return data_->bounds; }
bool FieldHeatMapOverlay::draw(SkCanvas& canvas, const core::CanvasProjection& projection, std::uint32_t color) const {
  const RenderCacheScope gpu_scope(detail::render_caches(), canvas.recordingContext());
  const auto& bounds = data_->bounds;
  const auto first = projection.world_to_physical({bounds.x, bounds.y});
  const auto last = projection.world_to_physical({bounds.x + bounds.width, bounds.y + bounds.height});
  const auto rect = SkRect::MakeLTRB(float(first.x), float(first.y), float(last.x), float(last.y));
  SkPaint paint;
  paint.setColor(SkColorSetARGB(112, (color >> 16) & 0xff, (color >> 8) & 0xff, color & 0xff));
  // Nothing may be reading this map yet, so the overlay advances it as an FX stage would.
  SceneDrawMetrics metrics;
  if (auto* surface = data_->growth ? canvas.getSurface() : nullptr)
    detail::prepare_growth_parameters(*surface, data_->growth_effect, core::EvaluationQuality::preview, metrics);
  if (data_->curvature || data_->growth) {
    const double scale = (last.x - first.x) / bounds.width;
    auto shader = data_->curvature ? detail::curvature_parameter_shader(*data_->curvature, bounds, scale, 1)
                                   : detail::growth_parameter_shader(*data_->growth, bounds, scale, 1);
    const auto& effect = tint_runtime();
    if (!shader || !effect) return metrics.paint_refine_pending;
    auto raster = SkShaders::Color(SK_ColorTRANSPARENT);
    if (data_->image) {
      const auto to_view = SkMatrix::RectToRect(SkRect::Make(data_->image->bounds()), rect);
      raster = data_->image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp,
          SkSamplingOptions(SkFilterMode::kLinear), &to_view);
    }
    SkRuntimeShaderBuilder builder(effect);
    builder.child("field") = std::move(shader);
    builder.child("raster") = std::move(raster);
    builder.uniform("origin") = SkV2{float(first.x), float(first.y)};
    builder.uniform("tint") = SkV4{float((color >> 16) & 0xff) / 255, float((color >> 8) & 0xff) / 255,
                                    float(color & 0xff) / 255, 112.F / 255};
    paint.setShader(builder.makeShader()); paint.setAlpha(255);
    canvas.drawRect(rect, paint);
  } else if (data_->image) canvas.drawImageRect(data_->image, rect, SkSamplingOptions(SkFilterMode::kLinear), &paint);
  return metrics.paint_refine_pending;
}
}  // namespace vecto::renderer
