#include "knife_evaluator.hpp"
#include "draw_item_paint.hpp"
#include "vecto/core/knife.hpp"
#include "vecto/core/brush_behavior.hpp"
#include "vecto/geometry/knife.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <list>
#include <limits>

namespace vecto::core {
namespace {
struct Cutter final {
  std::shared_ptr<const CanonicalPath> path;
  AffineTransform world;
  bool seam{};
};
struct CutGeometry final {
  std::shared_ptr<const CanonicalPath> source;
  std::vector<CanonicalPath> gaps, seams;
  EvaluationQuality quality{};
  bool filled{};
  geometry::KnifeFillResult fill;
  std::vector<geometry::ArcLengthTable> piece_boundaries;
  geometry::KnifeCurveResult curves;
  std::size_t elements{};
};

double boundary_distance(const geometry::ArcLengthTable& table, Point p) {
  double nearest = std::numeric_limits<double>::infinity();
  const auto chord = [&](Point a, Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    const double t = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0, 1.0) : 0;
    const double x = p.x - a.x - t * dx, y = p.y - a.y - t * dy;
    nearest = std::min(nearest, x * x + y * y);
  };
  for (const auto& contour : table.contours) for (const auto& segment : contour.segments) {
    if (segment.leaves.empty()) chord(segment.cubic.front(), segment.cubic.back());
    else for (const auto& leaf : segment.leaves) chord(leaf.cubic.front(), leaf.cubic.back());
  }
  return nearest;
}

std::vector<Cutter> cutter_geometry(const Document& document, const Uuid& knife,
    const std::vector<DrawItem>& inputs, EvaluationQuality quality) {
  std::vector<Cutter> result;
  for (const auto& item : inputs) {
    if (!item.path || knife_branch_role(document, knife, item.source.text().empty() ? item.owner : item.source) != KnifeBranchRole::cutters) continue;
    const auto append = [&](const EvaluatedAppearanceEntry& entry) {
      if (entry.kind != AppearanceEntryKind::stroke) return;
      if (entry.stroke_width == 0) { result.push_back({item.path, item.world_matrix, true}); return; }
      CanonicalPath outline;
      if (geometry::uses_variable_width_stroke(entry)) {
        const auto table = geometry::build_arc_length_table(*item.path, quality);
        for (const auto& polygon : geometry::variable_width_stroke_coverage(entry, table)) {
          if (polygon.size() < 3) continue;
          outline.elements.push_back({PathVerb::move, {polygon.front()}});
          for (std::size_t i = 1; i < polygon.size(); ++i)
            outline.elements.push_back({PathVerb::line, {polygon[i]}});
          outline.elements.push_back({PathVerb::close, {}});
        }
        outline = *transform_canonical_path(std::make_shared<const CanonicalPath>(std::move(outline)), {});
      } else outline = expand_canonical_stroke(*item.path, entry.stroke_width, entry.stroke_cap,
          entry.stroke_join, entry.miter_limit, entry.dash_pattern, entry.dash_offset);
      if (!outline.elements.empty()) result.push_back({std::make_shared<const CanonicalPath>(std::move(outline)), item.world_matrix, false});
    };
    for (const auto& entry : item.appearance_program) append(entry);
    if (!item.appearance_resolved && item.stroke) {
      EvaluatedAppearanceEntry entry; entry.kind = AppearanceEntryKind::stroke;
      entry.stroke_width = item.stroke->width; entry.stroke_cap = item.stroke->cap;
      append(entry);
    }
  }
  return result;
}

// A fragment's source interval wraps through a closed contour's start point
// when its end is not after its start.
bool fragment_contains(const geometry::KnifeCurveFragment& part, double u) noexcept {
  return part.end > part.start ? u > part.start && u < part.end
                               : u > part.start || u < part.end;
}

// A source coordinate inside the fragment as 0..1 along the fragment.
double fragment_position(const geometry::KnifeCurveFragment& part, double u) noexcept {
  const double span = part.end > part.start ? part.end - part.start : part.end + 1.0 - part.start;
  const double offset = u >= part.start ? u - part.start : u + 1.0 - part.start;
  return offset / span;
}

// Restrict the source ramp to its surviving interval. Stops remain linear in the
// same color space, so this is exact and can be stored as an ordinary curve ramp.
void restrict_paint(EvaluatedAppearanceEntry& entry, const geometry::KnifeCurveFragment& part) {
  // Dashes continue the source contour's phase rather than restarting at the cut.
  if (!entry.dash_pattern.empty()) entry.dash_offset += part.start * part.source_length;
  if (entry.path_length_material && entry.path_length_material->mode == PathGradientMode::along_curve) {
    const auto source = *entry.path_length_material;
    auto& material = *entry.path_length_material;
    material.reverse = false; material.stops.clear();
    material.stops.push_back({{}, 0, geometry::to_document_color(geometry::sample_path_gradient(source, part.start))});
    for (auto stop : source.stops) {
      const double u = source.reverse ? 1.0 - stop.offset : stop.offset;
      if (fragment_contains(part, u)) { stop.offset = fragment_position(part, u); material.stops.push_back(stop); }
    }
    material.stops.push_back({{}, 1, geometry::to_document_color(geometry::sample_path_gradient(source, part.end))});
    std::stable_sort(material.stops.begin(), material.stops.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
  }
  if (!entry.stroke_width_profile.empty()) {
    const auto contour = part.path.contour_sources.empty() ? Uuid{} : part.path.contour_sources.front().contour;
    const auto profile = geometry::prepare_width_profile(entry.stroke_width_profile, contour);
    std::vector<StrokeWidthKnot> knots;
    const auto append = [&](double u, double position) { knots.push_back({{}, position,
        geometry::sample_width_profile(profile, u, true), geometry::sample_width_profile(profile, u, false)}); };
    append(part.start, 0.0);
    for (const auto& knot : profile)
      if (fragment_contains(part, knot.position)) append(knot.position, fragment_position(part, knot.position));
    append(part.end, 1.0);
    std::ranges::stable_sort(knots, {}, &StrokeWidthKnot::position);
    entry.stroke_width_profile = std::move(knots);
  }
  // Width Field modulation has per-source-contour coordinates. Transport it onto
  // the retained contour rather than stretching the original field over a gap.
  for (auto& modulation : entry.stroke_width_modulations) if (modulation) {
    auto next = std::make_shared<geometry::StrokeWidthModulation>(); next->maximum = modulation->maximum;
    if (part.contour < modulation->contours.size()) {
      const auto& source = modulation->contours[part.contour];
      std::vector<geometry::WidthProfilePoint> knots;
      const auto append = [&](double u, double position) { knots.push_back({position,
          geometry::sample_width_profile(source, u, true), geometry::sample_width_profile(source, u, false)}); };
      append(part.start, 0.0);
      for (const auto& knot : source)
        if (fragment_contains(part, knot.position)) append(knot.position, fragment_position(part, knot.position));
      append(part.end, 1.0);
      std::ranges::stable_sort(knots, {}, &geometry::WidthProfilePoint::position);
      next->contours.push_back(std::move(knots));
    }
    modulation = std::move(next);
  }
  if (!entry.source_pressure_profile.empty()) {
    const auto& profile = entry.source_pressure_profile;
    std::vector<PathPressureKnot> next;
    const auto append = [&](double u, double position) {
      const auto upper = std::upper_bound(profile.begin(), profile.end(), u, [](double v, const auto& p) { return v < p.position; });
      auto p = upper == profile.begin() ? profile.front() : *(upper - 1);
      if (upper != profile.end() && upper != profile.begin()) {
        const double t = (u - p.position) / std::max(1e-12, upper->position - p.position);
        p.pressure = std::lerp(p.pressure, upper->pressure, t); p.tilt_x = std::lerp(p.tilt_x, upper->tilt_x, t);
        p.tilt_y = std::lerp(p.tilt_y, upper->tilt_y, t); p.velocity = std::lerp(p.velocity, upper->velocity, t);
        p.roll = brush_roll_lerp(p.roll, upper->roll, t);
      }
      p.position = position; next.push_back(p);
    };
    append(part.start, 0.0);
    for (const auto& p : profile)
      if (fragment_contains(part, p.position)) append(p.position, fragment_position(part, p.position));
    append(part.end, 1.0);
    std::ranges::stable_sort(next, {}, &PathPressureKnot::position);
    entry.source_pressure_profile = std::move(next);
  }
  entry.path_length_table.reset(); entry.brush_coverage.reset();
}

}  // namespace

struct KnifeCache final { std::list<CutGeometry> entries; std::size_t elements{}; };
std::shared_ptr<KnifeCache> make_knife_cache() { return std::make_shared<KnifeCache>(); }

std::vector<DrawItem> evaluate_knife(const Document& document, const GenerateModifierIntent& knife,
    const Uuid& owner, const std::vector<DrawItem>& inputs, EvaluationQuality quality,
    KnifeCache& cache, EvaluationMetrics& metrics, std::optional<EvaluationWarning>& warning, bool visible) {
  std::vector<DrawItem> output;
  const auto cutters = knife.enabled ? cutter_geometry(document, knife.id, inputs, quality) : std::vector<Cutter>{};
  std::uint32_t member{};
  for (const auto& source : inputs) {
    if (knife_branch_role(document, knife.id, source.source.text().empty() ? source.owner : source.source) != KnifeBranchRole::source) continue;
    if (!knife.enabled || cutters.empty() || !source.path) {
      auto item = source;
      // Conversion at an empty Trim pose still needs the Knife paint transport.
      if (!item.knife_piece_owner) { item.knife_piece_owner = knife.id; item.knife_piece_index = member++; }
      output.push_back(std::move(item)); continue;
    }
    const auto inverse_world = inverse(source.world_matrix);
    if (!inverse_world || !source.image_key.empty()) {
      warning = EvaluationWarning{knife.id, "Knife requires invertible vector sources", false}; output.push_back(source); continue;
    }
    CutGeometry key; key.source = source.path; key.quality = quality;
    key.filled = paints(source, AppearanceEntryKind::fill) &&
        std::ranges::any_of(source.path->elements, [](const auto& e) { return e.verb == PathVerb::close; });
    for (const auto& cutter : cutters) {
      auto path = *transform_canonical_path(cutter.path, compose(*inverse_world, cutter.world));
      (cutter.seam ? key.seams : key.gaps).push_back(std::move(path));
    }
    const auto found = std::ranges::find_if(cache.entries, [&](const auto& e) {
      return e.source == key.source && e.quality == key.quality && e.filled == key.filled && e.gaps == key.gaps && e.seams == key.seams;
    });
    if (found != cache.entries.end()) { cache.entries.splice(cache.entries.begin(), cache.entries, found); ++metrics.generate_cache_hits; }
    else {
      ++metrics.generate_cache_misses;
      key.curves = geometry::cut_curve(*source.path, key.gaps, key.seams, quality, true);
      if (key.filled) key.fill = geometry::cut_fill(*source.path, key.gaps, key.seams, quality);
      if (key.curves.warning || key.fill.warning) {
        warning = EvaluationWarning{knife.id, key.curves.warning.value_or(key.fill.warning.value_or("Knife evaluation failed")), false};
        output.push_back(source); continue;
      }
      key.elements = key.source->elements.size();
      for (const auto& p : key.gaps) key.elements += p.elements.size();
      for (const auto& p : key.seams) key.elements += p.elements.size();
      for (const auto& p : key.curves.fragments) key.elements += p.path.elements.size();
      for (const auto& p : key.fill.pieces) key.elements += p->elements.size();
      for (const auto& piece : key.fill.pieces) {
        key.piece_boundaries.push_back(geometry::build_arc_length_table(*piece, quality));
        key.elements += key.piece_boundaries.back().accepted_leaves;
      }
      cache.elements += key.elements; cache.entries.push_front(std::move(key));
    }
    const auto& cut = cache.entries.front();
    const auto first_member = member;
    const auto make_item = [&](std::shared_ptr<const CanonicalPath> path, std::uint32_t index, bool edge) {
      auto item = source;
      if (item.source.text().empty()) item.source = item.owner;
      item.owner = owner; item.path = std::move(path);
      item.local_bounds = item.path->bounds; item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
      item.visual_bounds = item.transformed_bounds; item.paint_visible = visible && source.paint_visible;
      item.modifiers.push_back(knife.id); item.member_index = index;
      item.knife_piece_owner = knife.id; item.knife_piece_boundary = edge;
      item.knife_piece_index = index;
      return item;
    };
    if (cut.filled) for (const auto& piece : cut.fill.pieces) {
      auto item = make_item(piece, member++, false);
      if (!knife.knife_outline_cut_edges) paint_kind(item, AppearanceEntryKind::fill);
      output.push_back(std::move(item));
    }
    if ((!cut.filled || !knife.knife_outline_cut_edges) && paints(source, AppearanceEntryKind::stroke))
      for (const auto& part : cut.curves.fragments) {
        std::uint32_t index = member;
        if (cut.filled) {
          if (cut.fill.pieces.empty()) continue;
          const auto table = geometry::build_arc_length_table(part.path, quality);
          const auto p = geometry::path_coordinate_at(table, 0, .5).point;
          // Native source curves can lie outside a flattened fill hit-test by
          // much more than epsilon. Association must never discard an outline.
          const auto at = std::ranges::min_element(cut.piece_boundaries, {},
              [&](const auto& boundary) { return boundary_distance(boundary, p); });
          index = first_member + static_cast<std::uint32_t>(at - cut.piece_boundaries.begin());
        } else ++member;
        auto item = make_item(std::make_shared<const CanonicalPath>(part.path), index, cut.filled);
        paint_kind(item, AppearanceEntryKind::stroke);
        for (auto& entry : item.appearance_program) restrict_paint(entry, part);
        for (auto& style : item.style_program) for (auto& entry : style.entries) restrict_paint(entry, part);
        output.push_back(std::move(item));
      }
    while (cache.entries.size() > 16 || cache.elements > 200'000) {
      cache.elements -= cache.entries.back().elements; cache.entries.pop_back();
    }
  }
  for (auto& item : output) if (item.knife_piece_owner == knife.id) {
    if (knife.enabled && !cutters.empty()) item.member_count = std::max(1U, member);
    update_appearance_visual_bounds(item);
  }
  return output;
}
}  // namespace vecto::core
