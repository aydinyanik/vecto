#include "skia_scene_draw_internal.hpp"
#include "skia_keying.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>

namespace vecto::renderer::detail {
namespace {
#include "skia_transition_shader.inc"
// The range is measured on disposable geometry, never through an image readback.
// It changes only the mapping of Progress, not the mask's geometric boundary.
double shape_distance(const core::EvaluatedEffect& effect, core::Point q) {
  double filled = 1000, line = 1000; int winding = 0;
  for (const auto& edge : effect.transition_segments) {
    const double dx = edge.to.x - edge.from.x, dy = edge.to.y - edge.from.y;
    const double x = q.x - edge.from.x, y = q.y - edge.from.y;
    const double t = std::clamp((x * dx + y * dy) / std::max(dx * dx + dy * dy, 1.e-12), 0., 1.);
    const double distance = std::hypot(x - t * dx, y - t * dy);
    if (!edge.closed) { line = std::min(line, distance); continue; }
    filled = std::min(filled, distance);
    const double cross = dx * y - dy * x;
    if (edge.from.y <= q.y && edge.to.y > q.y && cross > 0) ++winding;
    if (edge.from.y > q.y && edge.to.y <= q.y && cross < 0) --winding;
  }
  const bool inside = effect.transition_even_odd ? std::abs(winding) % 2 != 0 : winding != 0;
  return std::min(inside ? -filled : filled, line - effect.transition.stroke_width * .5);
}
} // namespace

sk_sp<SkShader> transition_shader(SkCanvas& canvas, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics, core::AffineTransform world,
    const GraphSideImage& wired_luma) {
  if (!input || source.empty()) return {};
  const auto& s = effect.transition;
  if (s.mode == core::TransitionMode::shape && s.shape == core::TransitionShape::custom && effect.transition_segments.empty()) return {};
  static const sk_sp<SkRuntimeEffect> runtime = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kTransitionShader));
    if (!result.effect) std::fprintf(stderr, "Transition shader compilation failed: %s\n", result.errorText.c_str());
    return std::move(result.effect);
  }();
  if (!runtime) return {};
  SkRuntimeEffectBuilder builder(runtime);
  const auto input_shader = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("inputImage") = input_shader;
  sk_sp<SkShader> control = input_shader;
  std::array<float, 2> image_size{1, 1};
  if (s.mode == core::TransitionMode::noise) {
    // Transition UVs follow raster Y-down; the shared map supplies noise Y-up.
    const core::AffineTransform from_uv{source.width,0,0,source.height,source.x,source.y};
    auto local = from_uv;
    if (effect.noise_object_mapping) {
      if (effect.transition_noise.mapping == core::ScalarNoiseMapping::canvas) world = {};
      else if (effect.transition_noise.mapping == core::ScalarNoiseMapping::object_space)
        local = core::compose(*effect.noise_object_mapping, local);
    }
    const auto map = core::compose(core::scalar_noise_mapping_transform(
        effect.transition_noise.mapping, source, world), local);
    control = scalar_noise_shader(effect.transition_noise, map, quality,
        {1/(source.width*scale*s.map_scale),0}, {0,1/(source.height*scale*s.map_scale)});
  }
  if (s.mode == core::TransitionMode::luma && s.luma == core::TransitionLuma::image) {
    // A Luma input wired in an FX Graph lies in this raster, like a captured luma source.
    auto image = wired_luma.wired ? wired_luma.image : resident_image(canvas, effect.transition_image, metrics);
    if (!wired_luma.wired && effect.transition_scene) {
      auto target = canvas.makeSurface(working_surface_info(input->width(), input->height()));
      if (!target) { ++metrics.effect_surface_failures; return {}; }
      ++metrics.effect_surface_allocations;
      image = keying_source(*target,effect.transition_scene,bounds,scale,world,metrics);
    }
    if (image) {
      control = image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
      image_size = {float(image->width()), float(image->height())};
    } else if (wired_luma.wired) {
      // A transparent wired Luma reads black everywhere.
      control = SkShaders::Color(SK_ColorTRANSPARENT);
      image_size = {1.f, 1.f};
    } else {
      return {};
    }
  }
  if (!control) return {};
  builder.child("controlMap") = std::move(control);
  builder.uniform("imageSize") = image_size;
  const double angle = s.angle * std::numbers::pi / 180;
  const double c = std::cos(angle), sn = std::sin(angle), shortest = std::min(source.width, source.height);
  builder.uniform("origin") = std::array<float, 2>{float((source.x - bounds.x) * scale), float((source.y - bounds.y) * scale)};
  builder.uniform("frame") = std::array<float, 2>{float(source.width * scale), float(source.height * scale)};
  builder.uniform("center") = std::array<float, 2>{float(s.center_x), float(s.center_y)};
  builder.uniform("direction") = std::array<float, 2>{float(c), float(sn)};
  builder.uniform("mappingOffset") = std::array<float, 2>{float(s.map_x), float(s.map_y)};
  const auto integer = [&](const char* name, auto value) { builder.uniform(name) = static_cast<int>(value); };
  const auto number = [&](const char* name, auto value) { builder.uniform(name) = static_cast<float>(value); };
  integer("mode", s.mode); integer("shape", s.shape); integer("pattern", s.pattern);
  integer("ordering", s.order); integer("luma", s.luma); integer("segments", s.segments);
  integer("points", s.points); integer("columns", s.columns); integer("rows", s.rows); integer("seed", s.seed);
  number("progress", s.progress); number("softness", s.softness); number("reveal", s.reveal); number("reverse", s.reverse);
  number("aspect", s.aspect); number("innerRadius", s.inner_radius); number("stagger", s.stagger);
  number("randomOrder", s.random_order); number("randomTiming", s.random_timing); number("balance", s.balance);
  number("slideDistance", s.slide_distance); number("strokeWidth", s.stroke_width);
  number("mapScale", s.map_scale); number("contrast", s.luma_contrast); number("bias", s.luma_bias);
  std::array<float, 128 * 4> edges{};
  std::array<float, 128> closed{};
  const auto count = std::min<std::size_t>(128, effect.transition_segments.size());
  for (std::size_t i = 0; i < count; ++i) {
    const auto& edge = effect.transition_segments[i];
    edges[i * 4] = float(edge.from.x); edges[i * 4 + 1] = float(edge.from.y);
    edges[i * 4 + 2] = float(edge.to.x); edges[i * 4 + 3] = float(edge.to.y);
    closed[i] = edge.closed ? 1.f : 0.f;
  }
  builder.uniform("edges").set(edges.data(), static_cast<int>(edges.size()));
  builder.uniform("closed").set(closed.data(), static_cast<int>(closed.size()));
  integer("segmentCount", static_cast<int>(count));
  integer("evenOdd", effect.transition_even_odd);
  const bool custom = s.mode == core::TransitionMode::shape &&
      s.shape == core::TransitionShape::custom && count != 0;
  double maximum = 1.e-6, low = std::numeric_limits<double>::max(), high = -low;
  if (s.mode == core::TransitionMode::shape) for (int y = 0; y <= 16; ++y) for (int x = 0; x <= 16; ++x) {
    const double dx = (x / 16. - s.center_x) * source.width / shortest;
    const double dy = (y / 16. - s.center_y) * source.height / shortest;
    const core::Point q{(dx * c + dy * sn) / s.aspect, -dx * sn + dy * c};
    double d = std::hypot(q.x, q.y);
    if (s.shape == core::TransitionShape::rectangle) d = std::max(std::abs(q.x), std::abs(q.y));
    if (s.shape == core::TransitionShape::diamond) d = std::abs(q.x) + std::abs(q.y);
    if (s.shape == core::TransitionShape::star) {
      const double sector = std::numbers::pi / s.points;
      const double theta = std::atan2(q.x, -q.y);
      const double a = std::abs(theta + sector - std::floor((theta + sector) / (2 * sector)) * (2 * sector) - sector);
      d *= (s.inner_radius * std::sin(sector - a) + std::sin(a)) / (s.inner_radius * std::sin(sector));
    }
    maximum = std::max(maximum, d);
    if (custom) {
      const auto distance = shape_distance(effect, q);
      low = std::min(low, distance); high = std::max(high, distance);
    }
  }
  number("shapeLimit", maximum);
  builder.uniform("distanceRange") = std::array<float, 2>{float(custom ? low : 0), float(custom ? high : 1)};
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
