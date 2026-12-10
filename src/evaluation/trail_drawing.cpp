#include "trail_evaluator.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <cmath>

namespace vecto::core {
namespace {
void measure_bounds(CanonicalPath& path) {
  const auto first = path.elements.front().points[0];
  double left = first.x, right = first.x, top = first.y, bottom = first.y;
  for (const auto& element : path.elements)
    for (std::size_t i = 0; i < (element.verb == PathVerb::cubic ? 3U : 1U); ++i) {
      const auto p = element.points[i];
      left = std::min(left, p.x); right = std::max(right, p.x);
      top = std::min(top, p.y); bottom = std::max(bottom, p.y);
    }
  path.bounds = {left, top, right-left, bottom-top};
}
double frame_at(std::span<const TrailSample> samples, const geometry::ArcLengthTable& table, double distance) {
  const auto coordinate = geometry::path_coordinate_at(table, 0, distance);
  const auto index = std::min(coordinate.segment, samples.size() - 2);
  return std::lerp(samples[index].frame, samples[index + 1].frame, coordinate.parameter);
}
} // namespace

std::optional<TrailStrandCurve> trail_strand_curve(const GenerateModifierIntent& generate,
    const TrailStrand& strand, AffineTransform inv, const TrailFieldSamplers& fields,
    std::uint32_t index, std::uint32_t count, EvaluationQuality quality) {
  std::vector<TrailSample> knots;
  for (const auto& sample : strand.samples) {
    if (!knots.empty() && knots.back().position == sample.position) knots.back().frame = sample.frame;
    else knots.push_back(sample);
  }
  if (knots.size() < 2) return std::nullopt;
  CanonicalPath path;
  path.elements.push_back({PathVerb::move, {{knots.front().position, {}, {}}}});
  for (std::size_t i = 1; i < knots.size(); ++i) {
    const auto a = knots[i - 1].position, b = knots[i].position;
    const auto local = transform_point(inv, b);
    const auto smooth = trail_field_number(fields, "trail.smoothing", generate.trail.smoothing, 0, 1,
        local, index, count);
    if (smooth > 0 && knots.size() > 2) {
      const auto before = knots[i > 1 ? i - 2 : i - 1].position;
      const auto after = knots[std::min(i + 1, knots.size() - 1)].position;
      const Point start{std::lerp(a.x + (b.x-a.x)/3, a.x + (b.x-before.x)/6, smooth),
                        std::lerp(a.y + (b.y-a.y)/3, a.y + (b.y-before.y)/6, smooth)};
      const Point end{std::lerp(b.x - (b.x-a.x)/3, b.x - (after.x-a.x)/6, smooth),
                      std::lerp(b.y - (b.y-a.y)/3, b.y - (after.y-a.y)/6, smooth)};
      path.elements.push_back({PathVerb::cubic, {{start, end, b}}});
    } else path.elements.push_back({PathVerb::line, {{b, {}, {}}}});
  }
  measure_bounds(path);
  auto original = geometry::build_arc_length_table(path, quality);
  if (original.contours.empty() || original.contours.front().length <= 1e-9) return std::nullopt;
  // Smoothing can lengthen a chord. Enforce the distance/speed/rest limit on
  // the actual world-space curve, with an exactly clipped oldest endpoint.
  const double total = original.contours.front().length;
  const double first = std::isfinite(strand.maximum_length) ? std::clamp(1 - strand.maximum_length / total, 0.0, 1.0) : 0;
  if (first >= 1) return std::nullopt;
  if (first > 0) path = geometry::path_interval(original, 0, first, 1);
  measure_bounds(path);
  return TrailStrandCurve{std::move(path), std::move(original), first, std::move(knots)};
}

std::vector<DrawItem> draw_trail_history(const Document& document, const GenerateModifierIntent& generate,
    const ArtboardIntent& artboard, const Uuid& owner, AffineTransform world,
    const TrailHistory& history, const TrailFieldSamplers& fields, EvaluationQuality quality,
    std::optional<EvaluationWarning>& warning, bool visible) {
  std::vector<DrawItem> output;
  const auto inv = inverse(world);
  if (!inv) return output;
  std::uint32_t member{};
  for (const auto& [identity, strand] : history.strands) {
    const auto index = member++;
    auto curve = trail_strand_curve(generate, strand, *inv, fields, index,
        static_cast<std::uint32_t>(history.strands.size()), quality);
    if (!curve) continue;
    const auto& path = curve->path;
    const auto& original = curve->original;
    const auto& knots = curve->knots;
    const double first = curve->first;
    const auto clipped = geometry::build_arc_length_table(path, quality);
    auto local_path = transform_canonical_path(std::make_shared<const CanonicalPath>(path), *inv);
    const auto local_lengths = geometry::build_arc_length_table(*local_path, quality);
    if (local_lengths.contours.empty()) continue;
    auto width = std::make_shared<geometry::StrokeWidthModulation>();
    width->contours.emplace_back();
    const double oldest = frame_at(knots, original, first), newest = knots.back().frame;
    for (std::size_t i = 0; i <= 256; ++i) {
      const double t = double(i) / 256;
      const auto coordinate = geometry::path_coordinate_at(local_lengths, 0, t);
      const double world_t = geometry::normalized_length_at_parameter(clipped, 0, coordinate.segment, coordinate.parameter);
      const double age = newest > oldest ?
          (frame_at(knots, original, std::lerp(first, 1.0, world_t)) - oldest) / (newest - oldest) : world_t;
      const double axis = generate.trail.remap_by == TrailRemapBy::age ? age : world_t;
      const double multiplier = trail_field_number(fields, "trail.thickness", generate.trail.thickness, 0, 100,
          coordinate.point, index, static_cast<std::uint32_t>(history.strands.size()));
      const double value = multiplier * std::clamp(evaluate_spline_profile(generate.trail.thickness_remap, axis).value_or(1), 0.0, 4.0);
      width->contours.front().push_back({t, value, value});
      width->maximum = std::max(width->maximum, value);
    }
    DrawItem item{owner, std::move(local_path), {}, decompose(world).value_or(TransformIntent{}), {}, artboard.id};
    item.source = generate.id;
    item.member_index = index;
    item.member_count = static_cast<std::uint32_t>(history.strands.size());
    item.world_matrix = world;
    item.local_bounds = item.path->bounds;
    item.paint_visible = visible;
    apply_appearance_program(document, generate.id, item, &warning);
    const auto stroke_only = [&](auto& entries) {
      std::erase_if(entries.edit(), [](const auto& entry) { return entry.kind != AppearanceEntryKind::stroke; });
      for (auto& entry : entries) entry.stroke_width_modulations.push_back(width);
    };
    stroke_only(item.appearance_program);
    for (auto& style : item.style_program) stroke_only(style.entries);
    item.transformed_bounds = transformed_bounds(item.local_bounds, world);
    item.visual_bounds = padded(item.transformed_bounds, 1);
    update_appearance_visual_bounds(item);
    output.push_back(std::move(item));
  }
  return output;
}
} // namespace vecto::core
