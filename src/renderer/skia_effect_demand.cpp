#include "skia_effect_demand.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/fx_repeat.hpp"
#include "vecto/core/masking.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace vecto::renderer::detail {
bool pointwise_color_effect(core::EffectType type) noexcept {
  using core::EffectType;
  switch (type) {
    case EffectType::hue_saturation_luminance: case EffectType::brightness_contrast_gamma:
    case EffectType::levels: case EffectType::curves: case EffectType::hsv_curves:
    case EffectType::gradient_map: case EffectType::unmultiply: case EffectType::posterize: case EffectType::threshold:
    case EffectType::ocio_color_space: case EffectType::ocio_file: case EffectType::ocio_look:
    case EffectType::ocio_display: case EffectType::ocio_cdl: case EffectType::invert_colors:
    case EffectType::color_replace: case EffectType::color_overlay: case EffectType::temperature_tint:
      return true;
    default: return false;
  }
}
namespace {
// center + a·s + b·t for s, t in [-1, 1]: a rectangle stays exact under affine maps.
struct Quad final { core::Point center, a, b; };
using Need = std::vector<Quad>;
// Nested loops multiply regions; past this many the region becomes its bounding box.
constexpr std::size_t kMaximumQuads = 512;

Quad quad(core::Rect r) noexcept {
  return {{r.x + r.width * .5, r.y + r.height * .5}, {r.width * .5, 0}, {0, r.height * .5}};
}
core::Rect bounds(const Quad& q) noexcept {
  const double ex = std::abs(q.a.x) + std::abs(q.b.x), ey = std::abs(q.a.y) + std::abs(q.b.y);
  return {q.center.x - ex, q.center.y - ey, 2 * ex, 2 * ey};
}
core::Rect bounds(const Need& need) noexcept {
  core::Rect result;
  for (const auto& q : need) result = united(result, bounds(q));
  return result;
}
// Moves every edge outward by `r`.
Quad padded(Quad q, double r) noexcept {
  const double la = std::hypot(q.a.x, q.a.y), lb = std::hypot(q.b.x, q.b.y);
  const double area = std::abs(q.a.x * q.b.y - q.a.y * q.b.x);
  if (la <= 1e-12 || lb <= 1e-12 || area <= 1e-12) return quad(core::padded(bounds(q), r));
  // Distances from the center to the edges along b and along a.
  const double fa = 1 + r / (area / lb), fb = 1 + r / (area / la);
  return {q.center, {q.a.x * fa, q.a.y * fa}, {q.b.x * fb, q.b.y * fb}};
}
void append(Need& need, const Need& more) {
  need.insert(need.end(), more.begin(), more.end());
  if (need.size() > kMaximumQuads) need = {quad(bounds(need))};
}

struct Walker final {
  const core::DrawItem& item;
  double texel;
  core::Rect demand;
  bool supported{true};
  core::EvaluatedEffect scratch;

  void record(const Need& need) { demand = united(demand, bounds(need)); }

  // The single value of a Field-driven parameter, or nullopt when it varies over the raster.
  static std::optional<double> uniform(const core::EvaluatedEffect& effect, std::string_view property, double base) {
    for (const auto& map : effect.parameter_maps)
      if (map.property == property)
        return (map.pass_program || map.pixels) && map.minimum == map.maximum ? std::optional{map.minimum} : std::nullopt;
    return base;
  }
  // Field maps reach at most their support.
  static double reach(const core::EvaluatedEffect& effect, std::string_view property, double base) {
    double result = base;
    for (const auto& map : effect.parameter_maps)
      if (map.property == property)
        result = std::max({result, map.support, std::abs(map.minimum), std::abs(map.maximum)});
    return result;
  }

  // Whether the stage input shows through in its own region: effect opacity, a blend mode
  // or a Mask on the effect mix it back in.
  static bool mixes_input(const std::vector<core::EvaluatedEffect>& effects, const core::EvaluatedEffect& effect) {
    const auto opacity = uniform(effect, "opacity", effect.opacity);
    if (!opacity || *opacity < 1.0 || effect.blend_mode != core::BlendMode::normal) return true;
    return std::ranges::any_of(effects, [&](const core::EvaluatedEffect& mask) {
      return mask.type == core::EffectType::mask && mask.enabled &&
          core::mask_targets(mask.mask.target, core::MaskTarget::effect) && (!mask.mask_target || *mask.mask_target == effect.effect);
    });
  }

  // The input region a stage reads to produce `need`.
  Need stage(const core::EvaluatedEffect& effect, Need need, bool mixes) {
    if (pointwise_color_effect(effect.type)) return need;
    using core::EffectType;
    switch (effect.type) {
      case EffectType::high_pass:
      case EffectType::gaussian_blur: {
        // Skia's Gaussian reads three sigmas; the radius is the sigma.
        const double r = 3 * reach(effect, "blur_radius", effect.blur_radius) + 2 * texel;
        for (auto& q : need) q = padded(q, r);
        return need;
      }
      case EffectType::texture_blend:
        return need;
      case EffectType::slope_blur:
        if (effect.slope_blur.edge == core::RasterTransformEdge::repeat ||
            effect.slope_blur.edge == core::RasterTransformEdge::mirror) {
          if (!effect.texture_source_bounds.empty()) return {quad(effect.texture_source_bounds)};
          supported = false;
          return need;
        }
        for (auto& q : need) q = padded(q, reach(effect, "slope_blur.intensity", effect.slope_blur.intensity) + 2 * texel);
        return need;
      case EffectType::st_map:
        // An arbitrary UV pass can read any incoming pixel, even outside the view.
        if (!effect.st_map_source_bounds.empty()) return {quad(effect.st_map_source_bounds)};
        supported = false; return need;
      case EffectType::transform: return transform(effect, std::move(need), mixes);
      default: supported = false; return need;
    }
  }

  // Inverse of transform_effect_shader: output p samples pivot + S⁻¹R(-a)(p - pivot - position).
  Need transform(const core::EvaluatedEffect& effect, Need need, bool mixes) {
    const auto& t = effect.transform;
    const auto value = [&](std::string_view property, double base) { return uniform(effect, property, base); };
    const auto px = value("transform.position_x", t.position_x), py = value("transform.position_y", t.position_y);
    const auto rotation = value("transform.rotation", t.rotation);
    const auto sx = value("transform.scale_x", t.scale_x), sy = value("transform.scale_y", t.scale_y);
    const auto ox = value("transform.pivot_x", t.pivot_x), oy = value("transform.pivot_y", t.pivot_y);
    if (!px || !py || !rotation || !sx || !sy || !ox || !oy) { supported = false; return need; }
    auto frame = effect.transform_source_bounds;
    if (frame.empty()) frame = item.path ? item.path->bounds : item.local_bounds;
    if (t.wrap || t.edge == core::RasterTransformEdge::repeat || t.edge == core::RasterTransformEdge::mirror) {
      need.push_back(quad(frame));
      return need;
    }
    const double scale_x = *sx, scale_y = t.uniform_scale ? *sx : *sy;
    // A collapsed axis renders nothing from the input.
    if (std::abs(scale_x) < 1e-6 || std::abs(scale_y) < 1e-6) return need;
    const double a = *rotation * std::numbers::pi / 180, c = std::cos(a), s = std::sin(a);
    const core::Point pivot{frame.x + frame.width * .5 + *ox, frame.y + frame.height * .5 + *oy};
    const auto linear = [&](core::Point v) { return core::Point{(c * v.x + s * v.y) / scale_x, (-s * v.x + c * v.y) / scale_y}; };
    Need result = mixes ? need : Need{};
    for (const auto& q : need) {
      const auto offset = linear({q.center.x - pivot.x - *px, q.center.y - pivot.y - *py});
      // Lanczos reads three texels each way, the other resamplings fewer.
      auto mapped = padded({{pivot.x + offset.x, pivot.y + offset.y}, linear(q.a), linear(q.b)}, 3 * texel);
      const auto box = bounds(mapped);
      // Transparent edges never read outside the incoming stage's frame.
      if (t.edge == core::RasterTransformEdge::transparent &&
          (box.x > frame.x + frame.width || box.y > frame.y + frame.height ||
           box.x + box.width < frame.x || box.y + box.height < frame.y)) continue;
      result.push_back(mapped);
    }
    if (result.size() > kMaximumQuads) result = {quad(bounds(result))};
    return result;
  }

  // The region a scope's input must cover so that its output covers `after`.
  Need scope(const std::vector<core::EvaluatedEffect>& effects, const std::optional<core::Uuid>& parent,
             const core::FxPass& pass, Need after, std::size_t depth) {
    if (depth > effects.size()) { supported = false; return after; }
    const auto children = core::fx_scope_children(effects, parent, pass);
    Need input_extra;  // read from the scope's input by branches (or the object original)
    for (auto child = children.rbegin(); child != children.rend() && supported; ++child) {
      const auto& effect = **child;
      if (effect.type == core::EffectType::mask) continue;  // masks multiply in place
      if (effect.type != core::EffectType::group) {
        if (!effect.enabled || !core::has_effect_opacity(effect)) continue;
        const auto& view = pass.path ? core::pass_view(effect, pass.path, scratch) : effect;
        after = stage(view, std::move(after), mixes_input(effects, view));
        record(after);
        continue;
      }
      if (!effect.enabled || !core::has_effect_opacity(effect) || effect.group_opacity <= 0.0) continue;
      const auto passes = core::fx_repeat_passes(effect);
      Need branch;
      if (passes <= 1) {
        branch = scope(effects, effect.effect, pass, after, depth + 1);
      } else {
        const bool all = effect.repeat.output == core::RepeatOutput::all;
        const bool accumulate = effect.repeat.mode == core::RepeatMode::accumulate;
        Need next;  // Accumulate: what the following pass reads from this one
        for (auto index = passes; index-- > 0 && supported;) {
          // Keep All shows every pass; Last Only shows the last one.
          Need out = all || index + 1 == passes ? after : Need{};
          if (accumulate) append(out, next);
          if (out.empty()) continue;
          record(out);
          auto in = scope(effects, effect.effect, core::enter_fx_pass(pass, index, passes), std::move(out), depth + 1);
          if (accumulate) next = std::move(in); else append(branch, in);
          // From Source + Last Only renders only the last pass.
          if (!accumulate && !all) break;
        }
        if (accumulate) append(branch, next);
        if (all && effect.repeat.include_source) append(branch, after);
      }
      record(branch);
      // Composition keeps the incoming result underneath (Replace places it at the stack position).
      if (effect.group_input == core::EffectGroupInput::previous_result) append(after, branch);
      else append(input_extra, branch);
    }
    append(after, input_extra);
    return after;
  }
};
} // namespace

std::optional<core::Rect> effect_demand_bounds(const core::DrawItem& item, core::Rect visible, double texel) {
  if (visible.empty() || !(texel > 0)) return std::nullopt;
  Walker walker{item, texel, visible};
  Need need{quad(visible)};
  // Styles run in order on the same raster; walk them backwards too.
  std::vector<const core::EvaluatedStyleProgram*> styles;
  for (const auto& style : item.style_program) styles.push_back(&style);
  for (auto style = styles.rbegin(); style != styles.rend() && walker.supported; ++style) {
    need = walker.scope((*style)->effects, std::nullopt, core::FxPass{}, std::move(need), 0);
    walker.record(need);
  }
  if (!walker.supported) return std::nullopt;
  return walker.demand;
}

bool effect_demand_modeled(const std::vector<core::EvaluatedStyleProgram>& styles) {
  // Which stages are modeled does not depend on the region or on the item's geometry.
  static const core::DrawItem item;
  const core::Rect visible{0, 0, 1, 1};
  Walker walker{item, 1.0, visible};
  Need need{quad(visible)};
  for (auto style = styles.rbegin(); style != styles.rend() && walker.supported; ++style)
    need = walker.scope(style->effects, std::nullopt, core::FxPass{}, std::move(need), 0);
  return walker.supported;
}
} // namespace vecto::renderer::detail
