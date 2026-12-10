#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/path_gradient.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace vecto::core {
namespace {

void include_point(Rect& bounds, bool& first, Point point) noexcept {
  if (first) {
    bounds = {point.x, point.y, 0.0, 0.0};
    first = false;
    return;
  }
  const double left = std::min(bounds.x, point.x);
  const double top = std::min(bounds.y, point.y);
  const double right = std::max(bounds.x + bounds.width, point.x);
  const double bottom = std::max(bounds.y + bounds.height, point.y);
  bounds = {left, top, right - left, bottom - top};
}

std::shared_ptr<const CanonicalPath> join_glyphs(
    const std::vector<EvaluatedGlyph>& glyphs, std::size_t start,
    std::size_t end) {
  auto path = std::make_shared<CanonicalPath>();
  bool first = true;
  end = std::min(end, glyphs.size());
  for (std::size_t index = start; index < end; ++index) {
    if (!glyphs[index].outline) continue;
    path->elements.insert(path->elements.end(),
                          glyphs[index].outline->elements.begin(),
                          glyphs[index].outline->elements.end());
    if (!glyphs[index].outline->bounds.empty()) {
      path->bounds = first ? glyphs[index].outline->bounds
                           : united(path->bounds, glyphs[index].outline->bounds);
      first = false;
    }
  }
  return path;
}

const EvaluatedTextLine* line_for(const EvaluatedTextLayout& layout,
                                  const EvaluatedGlyph& glyph) noexcept {
  const auto found = std::ranges::find_if(layout.lines, [&](const auto& line) {
    return glyph.byte_start >= line.byte_start &&
           (glyph.byte_start < line.byte_end ||
            (line.byte_start == line.byte_end &&
             glyph.byte_start == line.byte_start));
  });
  return found == layout.lines.end() ? nullptr : &*found;
}

}  // namespace

ArtisticTextEvaluation evaluate_artistic_text(
    const TextIntent& text,
    const std::shared_ptr<const EvaluatedTextLayout>& source_layout,
    const std::shared_ptr<const CanonicalPath>& source_path,
    const std::shared_ptr<const TextPaintPlan>& source_paint,
    EvaluationQuality quality) {
  ArtisticTextEvaluation result{source_layout, {}, source_paint};
  if (!text.path_binding) {
    result.path = source_layout ? join_glyphs(
        source_layout->glyphs, 0, source_layout->glyphs.size()) : nullptr;
    return result;
  }
  if (!source_layout || !source_path) {
    result.warning = "Artistic Text curve is unavailable";
    return result;
  }

  const auto& binding = *text.path_binding;
  const auto table = geometry::build_arc_length_table(*source_path, quality);
  if (binding.contour >= table.contours.size() ||
      table.contours[binding.contour].length <= 1.0e-9) {
    result.warning = "Artistic Text curve contour is empty or degenerate";
    return result;
  }
  const double contour_length = table.contours[binding.contour].length;
  double range_fraction = binding.end - binding.start;
  if (range_fraction <= 0.0) range_fraction += 1.0;
  const double range_length = range_fraction * contour_length;
  if (range_length <= 1.0e-9) {
    result.warning = "Artistic Text start and end points have no usable range";
    return result;
  }

  auto layout = std::make_shared<EvaluatedTextLayout>(*source_layout);
  double baseline_sum{};
  for (const auto& line : layout->lines) baseline_sum += line.baseline;
  result.average_baseline = layout->lines.empty()
      ? 0.0 : baseline_sum / static_cast<double>(layout->lines.size());

  const auto basis_at = [&](double along) {
    const double travel = std::clamp(along / range_length, 0.0, 1.0);
    double u = binding.flip_direction
        ? binding.end - travel * range_fraction
        : binding.start + travel * range_fraction;
    while (u < 0.0) u += 1.0;
    while (u > 1.0) u -= 1.0;
    const auto coordinate = geometry::path_coordinate_at(
        table, binding.contour, u);
    auto tangent = geometry::path_tangent_at(table, binding.contour, u);
    if (binding.flip_direction) {
      tangent.x = -tangent.x;
      tangent.y = -tangent.y;
    }
    const Point normal{-tangent.y, tangent.x};
    return std::tuple{coordinate.point, tangent, normal};
  };
  const auto mapped_point = [&](Point point) {
    const auto [origin, tangent, normal] = basis_at(point.x);
    const double normal_distance = point.y - result.average_baseline +
                                   binding.normal_offset;
    return Point{origin.x + normal.x * normal_distance,
                 origin.y + normal.y * normal_distance};
  };

  bool layout_first = true;
  Rect layout_bounds{};
  for (auto& glyph : layout->glyphs) {
    const auto* line = line_for(*source_layout, glyph);
    const double baseline = line ? line->baseline : result.average_baseline;
    const double along = glyph.position.x;
    if (along < -std::abs(glyph.advance) || along > range_length) {
      glyph.outline = std::make_shared<CanonicalPath>();
      glyph.on_path = true;
      continue;
    }
    const auto [origin, tangent, normal] = basis_at(along);
    glyph.position = {origin.x + normal.x *
        (baseline - result.average_baseline + binding.normal_offset),
        origin.y + normal.y *
        (baseline - result.average_baseline + binding.normal_offset)};
    glyph.tangent = tangent;
    glyph.normal = normal;
    glyph.on_path = true;

    auto mapped = std::make_shared<CanonicalPath>();
    if (glyph.outline) {
      mapped->fill_rule = glyph.outline->fill_rule;
      mapped->elements = glyph.outline->elements;
      bool first = true;
      Rect bounds{};
      for (auto& element : mapped->elements) {
        std::size_t count{};
        switch (element.verb) {
          case PathVerb::move:
          case PathVerb::line: count = 1; break;
          case PathVerb::quadratic: count = 2; break;
          case PathVerb::cubic: count = 3; break;
          case PathVerb::close: break;
        }
        for (std::size_t index = 0; index < count; ++index) {
          Point& point = element.points[index];
          if (binding.deform) {
            point = mapped_point(point);
          } else {
            const double dx = point.x - along;
            const double dy = point.y - baseline + binding.normal_offset;
            point = {origin.x + tangent.x * dx + normal.x * dy,
                     origin.y + tangent.y * dx + normal.y * dy};
          }
          include_point(bounds, first, point);
        }
      }
      mapped->bounds = first ? Rect{} : bounds;
    }
    glyph.outline = std::move(mapped);
    if (!glyph.outline->bounds.empty()) {
      layout_bounds = layout_first ? glyph.outline->bounds
                                   : united(layout_bounds, glyph.outline->bounds);
      layout_first = false;
    }
  }
  layout->geometry_bounds = layout_first ? Rect{} : layout_bounds;
  layout->layout_bounds = layout->geometry_bounds;

  auto paint = std::make_shared<TextPaintPlan>();
  if (source_paint) {
    paint->batches.reserve(source_paint->batches.size());
    for (const auto& batch : source_paint->batches) {
      auto mapped = batch;
      mapped.path = join_glyphs(layout->glyphs, batch.glyph_start,
                                batch.glyph_end);
      paint->batches.push_back(std::move(mapped));
    }
  }
  result.layout = std::move(layout);
  result.path = join_glyphs(result.layout->glyphs, 0,
                            result.layout->glyphs.size());
  result.paint_plan = std::move(paint);
  return result;
}

}  // namespace vecto::core
