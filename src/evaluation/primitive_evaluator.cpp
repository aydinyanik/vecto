#include "parallel_walk.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/color_exposure.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/point_population.hpp"
#include "cache_budgets.hpp"
#include "../geometry/barcode_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace vecto::core {
namespace {

ContentFingerprint primitive_cache_key(const PrimitiveIntent &value, const StrokeIntent* stroke) {
  ContentHasher stream;
  stream << value.id.text() << '|' << static_cast<unsigned>(value.kind) << '|'
         << std::hexfloat << value.width << '|' << value.height << '|'
         << value.radius << '|' << value.inner_radius << '|'
         << value.size << '|' << static_cast<unsigned>(value.tetromino_shape) << '|'
         << value.start_angle << '|' << value.sweep_angle << '|'
         << value.point_count << '|' << value.corner_radius << '|'
         << value.inner_corner_radius << '|' << value.thickness << '|'
         << value.head_length << '|' << value.double_sided << '|' << value.hole_radius << '|'
         << value.top_width << '|' << value.skew << '|' << value.seed << '|'
         << value.grid_x_segments << '|' << value.grid_y_segments << '|'
         << static_cast<unsigned>(value.grid_spacing_mode) << '|'
         << value.grid_spacing_linked << '|' << value.grid_vertical_lines << '|'
         << value.grid_horizontal_lines << '|' << value.grid_random_offset.x << '|'
         << value.grid_random_offset.y << '|' << value.grid_random_scale << '|'
         << value.grid_random_scale_bias << '|' << value.grid_random_rotation << '|'
         << value.rose_numerator << '|' << value.rose_denominator << '|'
         << value.maurer_rose_n << '|' << value.maurer_rose_d << '|'
         << value.lissajous_frequency_x << '|' << value.lissajous_frequency_y << '|'
         << value.lissajous_phase << '|'
         << value.hypocycloid_cusps << '|' << value.hypocycloid_levels << '|'
         << value.hypocycloid_phase << '|' << static_cast<unsigned>(value.fractal_algorithm) << '|'
         << value.fractal_order << '|';
  if (value.kind == PrimitiveKind::pattern_grid)
    for (const auto &property : pattern_grid_properties())
      stream << property.read(value.pattern_grid) << '|';
  if (value.kind == PrimitiveKind::qr_code)
    for (const auto& property : qr_code_properties())
      std::visit([&](const auto& entry) {
        if constexpr (std::is_same_v<std::decay_t<decltype(entry)>, std::string>)
          stream << entry.size() << ':' << entry << '|';
        else stream << entry << '|';
      }, property.read(value.qr_code));
  if (value.kind == PrimitiveKind::barcode) {
    for (const auto& property : barcode_properties()) {
      if (property.id == "primitive.barcode.background" || property.id == "primitive.barcode.segments") {
        continue;
      }
      std::visit([&](const auto& entry) {
        if constexpr (std::is_same_v<std::decay_t<decltype(entry)>, std::string>) {
          stream << entry.size() << ':' << entry << '|';
        } else if constexpr (!std::is_same_v<std::decay_t<decltype(entry)>, Color>) {
          stream << entry << '|';
        }
      }, property.read(value.barcode.read()));
    }
    for (const auto& segment : value.barcode.read().segments) {
      stream << segment.text.size() << ':' << segment.text << '|' << segment.eci << '|';
    }
  }
  if (stroke)
    stream << stroke->width << '|' << static_cast<unsigned>(stroke->cap);
  if (value.kind == PrimitiveKind::parametric_3d) {
    stream << value.parametric_3d.kind << value.parametric_3d.edges << value.parametric_3d.variant;
    for (const auto& spec : parametric_3d_numbers())
      stream << value.parametric_3d.*spec.member;
  }
  return stream.finish();
}

bool finite_rect(Rect value) noexcept {
  return is_finite(value.x) && is_finite(value.y) && is_finite(value.width) &&
         is_finite(value.height);
}

Rect primitive_stroke_bounds(const PrimitiveIntent &value, const StrokeIntent &stroke) noexcept {
  if (value.kind == PrimitiveKind::line) {
    const double half_length = value.width * 0.5;
    const double half_stroke = stroke.width * 0.5;
    const double cap = stroke.cap == StrokeCap::butt ? 0.0 : half_stroke;
    return {-half_length - cap, -half_stroke,
            value.width + cap * 2.0, stroke.width};
  }
  constexpr double pi = 3.14159265358979323846;
  const double sweep = std::clamp(value.sweep_angle, -360.0, 360.0);
  const double half = stroke.width * 0.5;
  Rect bounds{};
  bool first = true;
  const auto include = [&](Point point) {
    if (first) {
      bounds = {point.x, point.y, 0.0, 0.0};
      first = false;
      return;
    }
    const double right = std::max(bounds.x + bounds.width, point.x);
    const double bottom = std::max(bounds.y + bounds.height, point.y);
    bounds.x = std::min(bounds.x, point.x);
    bounds.y = std::min(bounds.y, point.y);
    bounds.width = right - bounds.x;
    bounds.height = bottom - bounds.y;
  };
  const auto point = [&](double radius, double degrees) {
    const double radians = degrees * pi / 180.0;
    return Point{radius * std::cos(radians), radius * std::sin(radians)};
  };
  const double low = std::min(value.start_angle, value.start_angle + sweep);
  const double high = std::max(value.start_angle, value.start_angle + sweep);
  const auto included = [&](double degrees) {
    return degrees + std::ceil((low - degrees) / 360.0) * 360.0 <=
           high + 1.0e-12;
  };
  for (const double radius :
       {std::max(0.0, value.radius - half), value.radius + half}) {
    include(point(radius, value.start_angle));
    include(point(radius, value.start_angle + sweep));
    for (const double cardinal : {0.0, 90.0, 180.0, 270.0})
      if (included(cardinal))
        include(point(radius, cardinal));
  }
  const Point start = point(value.radius, value.start_angle);
  const Point end = point(value.radius, value.start_angle + sweep);
  if (stroke.cap == StrokeCap::round) {
    include({start.x - half, start.y - half});
    include({start.x + half, start.y + half});
    include({end.x - half, end.y - half});
    include({end.x + half, end.y + half});
  } else if (stroke.cap == StrokeCap::square) {
    const double direction = sweep < 0.0 ? -1.0 : 1.0;
    for (const auto& [degrees, endpoint, sign] :
         {std::tuple{value.start_angle, start, -direction},
          std::tuple{value.start_angle + sweep, end, direction}}) {
      const double radians = degrees * pi / 180.0;
      const Point tangent{-std::sin(radians) * sign, std::cos(radians) * sign};
      const Point normal{std::cos(radians), std::sin(radians)};
      include({endpoint.x + tangent.x * half + normal.x * half,
               endpoint.y + tangent.y * half + normal.y * half});
      include({endpoint.x + tangent.x * half - normal.x * half,
               endpoint.y + tangent.y * half - normal.y * half});
    }
  }
  return bounds;
}

} // namespace

std::optional<DrawItem> RectangleEvaluator::make_primitive_item(
    const PrimitiveIntent &primitive, const BasePaint &paint, const ArtboardIntent &artboard,
    const Uuid &owner, AffineTransform world_matrix, EvaluationMetrics &update,
    std::optional<EvaluationWarning> &warning, std::vector<PatternGridMember>* members,
    ParallelWalkWrites* writes, const PrimitivePointFields* points) {
  ++update.intent_items_examined;
  if (!primitive.enabled)
    return std::nullopt;
  if (members) members->clear();
  // An open primitive is drawn by its stroke; without a visible width it has no item.
  const bool stroked = open_primitive(primitive.kind);
  const auto stroke = paint.stroke.value_or(StrokeIntent{});
  if (stroked && !(stroke.width > 0.0)) return std::nullopt;
  // Geometry read per point depends on where the Fields are, not on the intent
  // alone, so it is rebuilt instead of cached.
  const auto key = points ? ContentFingerprint{} : primitive_cache_key(primitive, stroked ? &stroke : nullptr);
  const auto* cached = points ? nullptr : find_path_entry(key, writes);
  std::optional<CacheEntry> uncached;
  if (!cached) {
    std::vector<PatternGridCell> cells;
    CacheEntry entry;
    entry.width = primitive.width;
    entry.height = primitive.height;
    entry.radius = primitive.radius;
    if (primitive.kind == PrimitiveKind::barcode) {
      try {
        // The shared geometry cache also serves bounds queries and inspector
        // diagnostics; it leases the runtime only when it must encode.
        const auto generated = barcode_geometry(primitive.barcode.read());
        entry.path = generated->path;
        entry.pattern_members = generated->members;
        if (!generated->diagnostic.empty()) {
          entry.barcode_diagnostic = std::make_shared<const std::string>(generated->diagnostic);
        }
      } catch (const std::exception& error) {
        warning = EvaluationWarning{primitive.id, error.what(), false};
        return std::nullopt;
      }
    } else {
      entry.path = std::make_shared<const CanonicalPath>(primitive.kind == PrimitiveKind::pattern_grid
          ? make_pattern_grid_path(primitive, &cells, points) : make_primitive_path(primitive, points));
    }
    // Batch tiles sharing an Index slot. Structured palettes need at most 32
    // draw paths, while Sequential deliberately retains one member per tile.
    std::map<std::uint32_t, CanonicalPath> grouped;
    for (const auto& cell : cells) {
      auto& member = grouped[cell.index];
      member.fill_rule = entry.path->fill_rule;
      for (auto i = cell.first; i < cell.end; ++i) {
        const auto& element = entry.path->elements[i];
        if (element.verb != PathVerb::close) {
          const auto p = element.points[0];
          if (member.elements.empty()) member.bounds = {p.x,p.y,0,0};
          const auto right = std::max(member.bounds.x+member.bounds.width,p.x);
          const auto bottom = std::max(member.bounds.y+member.bounds.height,p.y);
          member.bounds.x=std::min(member.bounds.x,p.x);member.bounds.y=std::min(member.bounds.y,p.y);
          member.bounds.width=right-member.bounds.x;member.bounds.height=bottom-member.bounds.y;
        }
        member.elements.push_back(element);
      }
    }
    for (auto& [index, member] : grouped)
      entry.pattern_members.push_back({std::make_shared<const CanonicalPath>(std::move(member)),
          index, cells.front().count});
    const auto limit = (primitive.kind == PrimitiveKind::fractal_curve ||
                        primitive.kind == PrimitiveKind::pattern_grid ||
                        primitive.kind == PrimitiveKind::qr_code ||
                        primitive.kind == PrimitiveKind::barcode) ? 4u :
        primitive.kind == PrimitiveKind::hypocycloid ? 128u : 32u;
    auto bytes = canonical_path_bytes(*entry.path);
    for (const auto& member : entry.pattern_members) bytes += canonical_path_bytes(*member.path);
    if (points) cached = &uncached.emplace(std::move(entry));
    else cached = &store_path_entry(key, primitive.id.text(), owner_group(primitive.id.text()), bytes,
        std::move(entry), limit, writes);
    ++update.source_path_evaluations;
    ++update.path_misses;
    ++update.geometry_version;
  } else {
    ++update.path_hits;
  }
  const auto deformed=physics_deformed_paths_.find(primitive.id.text());
  if (cached->barcode_diagnostic) {
    warning = EvaluationWarning{primitive.id, *cached->barcode_diagnostic, false, true};
  }
  if (members && deformed==physics_deformed_paths_.end()) *members = cached->pattern_members;
  const auto geometry=deformed==physics_deformed_paths_.end()?cached->path:deformed->second;
  if (!geometry || geometry->elements.empty())
    return std::nullopt;

  DrawItem item{owner,
                geometry,
                {},
                decompose(world_matrix).value_or(TransformIntent{}),
                stroked ? stroke.color : paint.fill.color,
                artboard.id};
  if (owner != primitive.id)
    item.source = primitive.id;
  item.world_matrix = world_matrix;
  item.role = stroked ? DrawRole::stroke : DrawRole::fill;
  if (stroked)
    item.stroke = stroke;
  item.local_bounds = item.path->bounds;
  if (primitive.kind == PrimitiveKind::parametric_3d)
    item.parametric_3d = std::make_shared<const Parametric3DIntent>(primitive.parametric_3d);
  if (stroked) {
    item.local_bounds =
        (deformed!=physics_deformed_paths_.end() || primitive.kind == PrimitiveKind::spiral ||
         primitive.kind == PrimitiveKind::grid || primitive.kind == PrimitiveKind::fractal_curve ||
         primitive.kind == PrimitiveKind::pattern_grid)
            ? padded(item.path->bounds, stroke.width * 0.5)
            : primitive_stroke_bounds(primitive, stroke);
  }
  item.transformed_bounds =
      transformed_bounds(item.local_bounds, item.world_matrix);
  item.visual_bounds = padded(item.transformed_bounds, 1.0);
  if (!finite_rect(item.transformed_bounds) ||
      !finite_rect(item.visual_bounds)) {
    warning = EvaluationWarning{
        primitive.id, "derived primitive geometry is non-finite or overflowed",
        true};
    return std::nullopt;
  }
  // A finite zero-scale transform is a valid empty result, not stale geometry.
  if (item.transformed_bounds.empty())
    return std::nullopt;
  return item;
}

} // namespace vecto::core
