#include "speed_lines_evaluator.hpp"
#include "effector_field_evaluator.hpp"
#include "generated_selection_evaluation.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/blend_color_interpolation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/geometry/speed_lines_layout.hpp"
#include <algorithm>
#include <cmath>
#include <string>

namespace vecto::core {
namespace {
constexpr std::size_t kMaximumItems = 65536;

// The longest connected run of the first child with geometry, in generator-local units.
std::vector<Point> child_guide(std::span<const DrawItem> children, AffineTransform to_local, EvaluationQuality quality) {
  for (const auto& child : children) {
    if (!child.path || child.path->elements.empty()) continue;
    const auto segments = flatten_path_blur_source(*child.path, compose(to_local, child.world_matrix), quality);
    std::vector<Point> best, current;
    double best_length = -1, current_length = 0;
    const auto flush = [&] {
      if (current.size() >= 2 && current_length > best_length) { best = current; best_length = current_length; }
      current.clear(); current_length = 0;
    };
    for (const auto& s : segments) {
      if (!current.empty() && std::hypot(s.from.x - current.back().x, s.from.y - current.back().y) > 1e-6) flush();
      if (current.empty()) current.push_back(s.from);
      current_length += std::hypot(s.to.x - s.from.x, s.to.y - s.from.y);
      current.push_back(s.to);
    }
    flush();
    if (!best.empty()) return best;
  }
  return {};
}
// Closed polygon relative to `origin`; collinear duplicates are harmless.
std::shared_ptr<const CanonicalPath> polygon(std::span<const Point> points, Point origin, FillRule rule = FillRule::non_zero) {
  CanonicalPath path;
  path.fill_rule = rule;
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const Point p{points[i].x - origin.x, points[i].y - origin.y};
    path.elements.push_back({i ? PathVerb::line : PathVerb::move, {{p}}});
    x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
  }
  path.elements.push_back({PathVerb::close, {}});
  path.bounds = {x0, y0, x1 - x0, y1 - y0};
  return std::make_shared<const CanonicalPath>(std::move(path));
}
void append_polygon(CanonicalPath& path, std::span<const Point> points) {
  for (std::size_t i = 0; i < points.size(); ++i) path.elements.push_back({i ? PathVerb::line : PathVerb::move, {{points[i]}}});
  path.elements.push_back({PathVerb::close, {}});
}
} // namespace

std::vector<DrawItem> evaluate_speed_lines(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generator, const Uuid& owner, AffineTransform world, std::span<const DrawItem> children,
    double frame, double time_seconds, EvaluationQuality quality, const AppearanceProbeResolver& effector_probe,
    const SoundAudioResolver& audio, std::optional<EvaluationWarning>& warning) {
  const auto fail = [&](std::string text) { warning = EvaluationWarning{generator.id, std::move(text), false}; return std::vector<DrawItem>{}; };
  const auto& intent = generator.speed_lines;
  const auto& s = intent.lines;
  const auto inv = inverse(world);
  if (!inv) return fail("Speed Lines generator has a non-invertible transform");
  const Rect frame_rect{-intent.frame_width * .5, -intent.frame_height * .5, intent.frame_width, intent.frame_height};
  std::vector<Point> guide;
  if (s.layout == SpeedLinesLayout::path) {
    guide = child_guide(children, *inv, quality);
    if (guide.empty()) return fail("Speed Lines Along Path needs a child path as its guide");
  }
  // Per-line Fields; All expands to every parameter target, never to the line-placement ones.
  auto layers = generator.field_assignments;
  std::vector<EffectFieldTarget> targets;
  for (const auto& p : speed_lines_properties())
    if (p.field_target && speed_lines_property_applies(s, p.id, false))
      targets.push_back({p.id, p.label, s.*p.member, p.minimum, p.maximum, p.neutral});
  targets.push_back({kSpeedLinesPresence, "Presence", 1, 0, 1, 0});
  targets.push_back({kSpeedLinesDensity, "Density", 1, 0, 100, 0});
  targets.push_back({kSpeedLinesClearZone, "Clear Zone", 1, 0, 1, 0});
  for (auto& layer : layers) if (std::ranges::find(layer.target_properties, "*") != layer.target_properties.end()) {
    layer.target_properties.clear();
    for (const auto& target : targets) if (effect_field_target_in_all(target.property))
      layer.target_properties.emplace_back(target.property);
  }
  geometry::SpeedLinesFieldSampler fields;
  FieldStackSampler sampler;
  if (!layers.empty()) {
    sampler = prepare_field_stack_sampler(eval, document, *inv, layers);
    if (!sampler) return fail("Speed Lines Field is unavailable");
    for (const auto& target : targets)
      if (!field_layers_for_target(layers, target.property).empty()) fields.driven.push_back(target.property);
    fields.value = [&](std::string_view property, Point anchor, std::size_t index, std::size_t count, double base) {
      const auto target = std::ranges::find(targets, property, &EffectFieldTarget::property);
      if (target == targets.end()) return base;
      const auto stable = std::uint32_t(index);
      const auto value = sampler.evaluate(base, anchor, stable, {nullptr, 0, &generator.id, generator.cloner_components, stable},
          {stable, std::uint32_t(std::max<std::size_t>(count, 1))}, property);
      return std::clamp(target->neutral + (value.value - target->neutral) * value.mask_weight(), target->minimum, target->maximum);
    };
  }
  geometry::SpeedLinesLayoutInput input;
  input.frame = frame_rect;
  input.frame_index = std::int64_t(std::floor(frame + 1e-6));
  input.seconds = time_seconds;
  input.path = guide;
  input.fields = fields.driven.empty() ? nullptr : &fields;
  input.max_vertices = 1u << 20;
  const auto layout = geometry::layout_speed_lines(s, input);
  if (layout.truncated) warning = EvaluationWarning{generator.id, "Speed Lines reached the vertex budget; lower Count or Bend", false};

  // Every line becomes one member placed at its start, so Effectors turn and
  // scale it in place; flash fills are members ahead of the lines.
  // Gradient/Fade lines carry a linear gradient from their first to their last
  // centerline point (member-local; curved lines follow its chord).
  struct Shape final {
    std::shared_ptr<const CanonicalPath> path; Point origin; Color color; std::uint32_t index;
    Point from{}, to{}; std::vector<GradientStop> stops{};
  };
  std::vector<Shape> shapes;
  const auto board = document.owning_artboard(generator.id);
  const auto tinted = [](Color color, double opacity) { color.alpha *= std::clamp(opacity, 0., 1.); return color; };
  // Stops sample Color -> End Color and the smoothstep Fade at the run's ends and
  // through each fade ramp, matching the FX's per-pixel finish.
  const bool fading = layout.fade_start > 0 || layout.fade_end > 0;
  const BlendColorInterpolator mix(s.color, s.end_color, BlendColorSpace::linear_srgb);
  static const std::array<Uuid, 10> stop_ids = [] {
    std::array<Uuid, 10> ids;
    for (std::size_t i = 0; i < ids.size(); ++i) ids[i] = Uuid("speed-lines-gradient-stop-" + std::to_string(i));
    return ids;
  }();
  const auto shade = [&](Shape& shape, const geometry::SpeedLine& line) {
    if (line.gradient <= 0 && !fading) return;
    const auto& first = layout.vertices[line.first];
    const auto& last = layout.vertices[line.first + line.count - 1];
    const double a0 = first.along, a1 = last.along;
    if (a1 - a0 < 1e-6) return;
    const auto step = [](double x) { x = std::clamp(x, 0., 1.); return x * x * (3. - 2. * x); };
    const auto fade = [&](double a) {
      return (layout.fade_start > 0 ? step(a / layout.fade_start) : 1.) *
             (layout.fade_end > 0 ? step((1. - a) / layout.fade_end) : 1.);
    };
    std::vector<double> alongs{a0, a1};
    for (const double f : {.25, .5, .75, 1.}) {
      alongs.push_back(layout.fade_start * f);
      alongs.push_back(1. - layout.fade_end * f);
    }
    std::erase_if(alongs, [&](double a) { return a < a0 || a > a1; });
    std::ranges::sort(alongs);
    alongs.erase(std::unique(alongs.begin(), alongs.end(), [](double x, double y) { return y - x < 1e-6; }), alongs.end());
    for (std::size_t i = 0; i < alongs.size() && i < stop_ids.size(); ++i) {
      auto color = mix.sample(line.gradient * alongs[i]);
      color.alpha *= std::clamp(line.opacity, 0., 1.) * fade(alongs[i]);
      shape.stops.push_back({stop_ids[i], (alongs[i] - a0) / (a1 - a0), color});
    }
    shape.from = {first.point.x - line.start.x, first.point.y - line.start.y};
    shape.to = {last.point.x - line.start.x, last.point.y - line.start.y};
  };
  if (!layout.outside_fill.empty()) {
    CanonicalPath path;
    path.fill_rule = FillRule::even_odd;
    const std::array<Point, 4> rect{{{frame_rect.x, frame_rect.y}, {frame_rect.x + frame_rect.width, frame_rect.y},
        {frame_rect.x + frame_rect.width, frame_rect.y + frame_rect.height}, {frame_rect.x, frame_rect.y + frame_rect.height}}};
    append_polygon(path, rect);
    append_polygon(path, geometry::clip_polygon_to_rect(layout.outside_fill, frame_rect));
    path.bounds = frame_rect;
    shapes.push_back({std::make_shared<const CanonicalPath>(std::move(path)), {}, tinted(s.color, layout.fill_opacity), 0});
  }
  if (!layout.paper_fill.empty()) {
    const auto clipped = geometry::clip_polygon_to_rect(layout.paper_fill, frame_rect);
    if (clipped.size() >= 3) shapes.push_back({polygon(clipped, {}), {}, tinted(s.paper_color, layout.paper_opacity), 1});
  }
  for (const auto& line : layout.lines) {
    if (shapes.size() >= kMaximumItems) {
      warning = EvaluationWarning{generator.id, "Speed Lines generator output exceeds its 65536-shape budget", false};
      break;
    }
    const auto outline = geometry::clip_polygon_to_rect(geometry::speed_line_outline(layout, line), frame_rect);
    if (outline.size() < 3) continue;
    Shape shape{polygon(outline, line.start), line.start, tinted(line.paper ? s.paper_color : s.color, line.opacity),
                std::uint32_t(2 + (line.paper ? 0x40000000u : 0u) + line.id)};
    if (!line.paper) shade(shape, line);
    shapes.push_back(std::move(shape));
  }
  // Effectors tint the gradient stops too, so the fill is attached before them.
  static const Uuid fill_id{"speed-lines-gradient-fill"};
  const auto gradient_fill = [&](DrawItem& item, const Shape& shape) {
    const auto& b = item.local_bounds;
    if (b.width <= 1e-9 || b.height <= 1e-9) return;
    // Material coordinates are bounds-normalized with y up.
    const auto normalized = [&](Point p) { return Point{(p.x - b.x) / b.width, (b.y + b.height - p.y) / b.height}; };
    const Point s0 = normalized(shape.from), s1 = normalized(shape.to);
    const Point d{s1.x - s0.x, s1.y - s0.y};
    const double l2 = d.x * d.x + d.y * d.y;
    if (l2 <= 1e-18) return;
    AppearanceEntry fill;
    fill.id = fill_id;
    fill.kind = AppearanceEntryKind::fill;
    fill.color = shape.color;
    fill.material.type = FillMaterialType::linear_gradient;
    fill.material.type_discriminator = std::string(fill_material_type_name(fill.material.type));
    fill.material.interpolation = BlendColorSpace::linear_srgb;
    fill.material.stops = shape.stops;
    AffineTransform m{d.x / l2, -d.y / l2, d.y / l2, d.x / l2, 0., 0.};
    m.tx = -(m.a * s0.x + m.c * s0.y);
    m.ty = -(m.b * s0.x + m.d * s0.y);
    fill.material.mapping_transform = m;
    auto entry = evaluate_appearance_entry(fill, {}, generator.id);
    entry.mapping_bounds = item.local_bounds;
    entry.mapping_world = item.world_matrix;
    item.appearance_program.push_back(std::move(entry));
    item.appearance_resolved = true;
  };
  const auto count = std::uint32_t(shapes.size());
  std::vector<DrawItem> result;
  result.reserve(shapes.size());
  const auto emit = [&](std::uint32_t member, const AffineTransform& placement, const EffectorOccurrence* occurrence) {
    const auto& shape = shapes[member];
    auto& item = result.emplace_back();
    item.owner = owner; item.source = generator.id;
    item.artboard_owner = board ? board->id : Uuid{};
    item.path = shape.path;
    item.local_bounds = shape.path->bounds;
    item.color = shape.color;
    item.world_matrix = compose(world, placement);
    item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
    if (!shape.stops.empty()) gradient_fill(item, shape);
    item.generated_instance = true; item.instance_index = shape.index; item.instance_source_index = 0;
    item.member_index = member; item.member_count = count; item.paint_visible = true;
    if (occurrence) apply_effector_appearance(item, *occurrence);
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    item.visual_bounds = padded(item.transformed_bounds, 1.0);
    select_generated_member(item, generator, member);
  };
  std::vector<AffineTransform> placements;
  std::vector<std::uint32_t> indices;
  placements.reserve(shapes.size()); indices.reserve(shapes.size());
  for (std::uint32_t i = 0; i < count; ++i) {
    placements.push_back({1, 0, 0, 1, shapes[i].origin.x, shapes[i].origin.y});
    indices.push_back(shapes[i].index);
  }
  if (generator.cloner_effectors.empty()) {
    for (std::uint32_t i = 0; i < count; ++i) emit(i, placements[i], nullptr);
  } else {
    const auto effected = evaluate_cloner_effectors(eval, document, generator, *inv, placements, indices, 1,
        {}, {}, effector_probe, time_seconds, audio);
    if (!effected.complete) return fail(effected.warning.value_or("Speed Lines effectors could not be evaluated"));
    if (effected.warning) warning = EvaluationWarning{generator.id, *effected.warning, false};
    for (const auto& occurrence : effected.occurrences)
      if (occurrence.occurrence_index < count) emit(occurrence.occurrence_index, occurrence.transform, &occurrence);
  }
  return result;
}
} // namespace vecto::core
