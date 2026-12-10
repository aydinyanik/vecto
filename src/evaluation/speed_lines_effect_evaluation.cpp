#include "speed_lines_effect_evaluation.hpp"
#include "curve_reference.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_fields.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// The longest connected run of the flattened guide, in owner coordinates.
std::vector<Point> guide_polyline(const CanonicalPath& path, EvaluationQuality quality) {
  const auto segments = flatten_path_blur_source(path, {}, quality);
  std::vector<Point> best, current;
  double best_length = -1, current_length = 0;
  const auto flush = [&] {
    if (current.size() >= 2 && current_length > best_length) { best = current; best_length = current_length; }
    current.clear();
    current_length = 0;
  };
  for (const auto& segment : segments) {
    if (!current.empty() && std::hypot(segment.from.x - current.back().x, segment.from.y - current.back().y) > 1e-6) flush();
    if (current.empty()) current.push_back(segment.from);
    current_length += std::hypot(segment.to.x - segment.from.x, segment.to.y - segment.from.y);
    current.push_back(segment.to);
  }
  flush();
  return best;
}
} // namespace

void bind_speed_lines_effects(const EvalContext& eval, const Document& document, std::vector<EvaluatedStyleProgram>& styles,
    Rect bounds, AffineTransform owner_inverse, const ArtboardIntent* board, double fps, EvaluationQuality quality) {
  // The Artboard frame in owner coordinates (the board's transform is identity in export).
  std::optional<Rect> artboard;
  if (board && board->width > 0 && board->height > 0)
    artboard = transformed_bounds(Rect{0, 0, board->width, board->height},
                                  compose(owner_inverse, affine_from(board->transform)));
  for (auto& style : styles) for (auto& effect : style.effects) {
    if (effect.type != EffectType::speed_lines) continue;
    effect.speed_lines_geometry = {};
    if (effect.warning && effect.warning->starts_with("Speed Lines")) effect.warning.reset();
    if (!effect.enabled || !has_effect_opacity(effect) || bounds.empty()) continue;
    auto settings = effect.speed_lines;
    // Center is relative to the owner's middle (or the Center Object's origin);
    // the Artboard frame lets a character's FX fill the shot behind it.
    Point origin{bounds.x + bounds.width * .5, bounds.y + bounds.height * .5};
    if (effect.speed_lines_center)
      if (const auto world = document.world_matrix(*effect.speed_lines_center))
        origin = transform_point(owner_inverse, transform_point(*world, {}));
    const Rect fill = settings.frame == SpeedLinesFrame::artboard && artboard ? *artboard : bounds;
    std::vector<Point> guide;
    if (settings.layout == SpeedLinesLayout::path) {
      if (effect.speed_lines_path)
        if (const auto path = evaluated_curve_reference(eval, document, *effect.speed_lines_path, owner_inverse, quality))
          guide = guide_polyline(*path, quality);
      if (guide.empty()) {
        effect.warning = "Speed Lines Along Path needs a guide path";
        continue;
      }
    }
    // Per-line Fields: the FX's explicit (or All) layers, sampled at line anchors.
    geometry::SpeedLinesFieldSampler fields;
    FieldStackSampler sampler;
    std::vector<EffectFieldTarget> targets;
    if (const auto* entries = document.effects.effect_entries(style.definition, effect.effect))
      for (const auto& intent : *entries) if (intent.id == effect.effect && !intent.fields.empty()) {
        const auto layers = effect_field_layers(intent);
        sampler = prepare_field_stack_sampler(eval, document, owner_inverse, layers);
        if (!sampler) break;
        targets = effect_field_targets(effect);
        for (const auto& target : targets)
          if (target.property != "opacity" && !field_layers_for_target(layers, target.property).empty())
            fields.driven.push_back(target.property);
      }
    if (!fields.driven.empty()) {
      fields.value = [&](std::string_view property, Point anchor, std::size_t index, std::size_t count, double base) {
        const auto target = std::ranges::find(targets, property, &EffectFieldTarget::property);
        if (target == targets.end()) return base;
        const auto value = sampler.evaluate(base, anchor, std::uint32_t(index), {},
            {std::uint32_t(index), std::uint32_t(std::max<std::size_t>(count, 1))}, property);
        return std::clamp(target->neutral + (value.value - target->neutral) * value.mask_weight(),
                          target->minimum, target->maximum);
      };
    }
    geometry::SpeedLinesLayoutInput input;
    input.frame = fill;
    input.origin = origin;
    const double frame = eval.frame_of(document);
    input.frame_index = std::int64_t(std::floor(frame + 1e-6));
    input.seconds = fps > 0 ? frame / fps : 0.;
    input.path = guide;
    input.fields = fields.driven.empty() ? nullptr : &fields;
    // Interactive previews coarsen tapers instead of dropping lines.
    input.max_vertices = quality == EvaluationQuality::interactive ? (1u << 19) : (1u << 21);
    input.roughness_geometry = false; // The renderer displaces edges per pixel.
    auto layout = geometry::layout_speed_lines(settings, input);
    if (layout.truncated) effect.warning = "Speed Lines reached the vertex budget; lower Count or Bend";
    effect.speed_lines_geometry.geometry = std::make_shared<const geometry::SpeedLinesGeometry>(std::move(layout));
    effect.speed_lines_geometry.frame = fill;
  }
}
} // namespace vecto::core
