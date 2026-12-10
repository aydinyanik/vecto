#include "sdf_blend_internal.hpp"
#include "point_math.hpp"

#include "vecto/core/document_properties.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace vecto::geometry {
namespace sdf_detail {
namespace {

constexpr std::size_t kMaximumGridPoints = 1'048'576;
constexpr std::size_t kMaximumGridDimension = 1'024;
constexpr std::size_t kBvhLeafSegments = 8;
constexpr std::size_t kTileCells = 8;

double segment_distance_squared(Point point, Point start, Point end) {
  if (start.x > end.x || (start.x == end.x && start.y > end.y))
    std::swap(start, end);
  const double dx = end.x - start.x;
  const double dy = end.y - start.y;
  const double length_squared = dx * dx + dy * dy;
  if (length_squared == 0.0) {
    const double x = point.x - start.x, y = point.y - start.y;
    return x * x + y * y;
  }
  const double amount = std::clamp(
      ((point.x - start.x) * dx + (point.y - start.y) * dy) /
          length_squared,
      0.0, 1.0);
  const double x = point.x - start.x - amount * dx;
  const double y = point.y - start.y - amount * dy;
  return x * x + y * y;
}

void extend(Bounds& target, Point point) {
  target.min_x = std::min(target.min_x, point.x);
  target.min_y = std::min(target.min_y, point.y);
  target.max_x = std::max(target.max_x, point.x);
  target.max_y = std::max(target.max_y, point.y);
}

Bounds segment_bounds(const std::vector<FlatSegment>& segments,
                      const std::vector<std::size_t>& indices) {
  Bounds result{std::numeric_limits<double>::infinity(),
                std::numeric_limits<double>::infinity(),
                -std::numeric_limits<double>::infinity(),
                -std::numeric_limits<double>::infinity()};
  for (const auto index : indices) {
    const auto& segment = segments[index];
    result.min_x = std::min(result.min_x, segment.min_x);
    result.min_y = std::min(result.min_y, segment.min_y);
    result.max_x = std::max(result.max_x, segment.max_x);
    result.max_y = std::max(result.max_y, segment.max_y);
  }
  return result;
}

std::unique_ptr<BvhNode> build_bvh(const std::vector<FlatSegment>& segments,
                                   std::vector<std::size_t> indices) {
  if (indices.empty()) return {};
  auto result = std::make_unique<BvhNode>();
  result->bounds = segment_bounds(segments, indices);
  if (indices.size() <= kBvhLeafSegments) {
    result->segments = std::move(indices);
    return result;
  }
  const bool x_axis = result->bounds.max_x - result->bounds.min_x >=
      result->bounds.max_y - result->bounds.min_y;
  std::ranges::sort(indices, [&](std::size_t first, std::size_t second) {
    const auto& a = segments[first];
    const auto& b = segments[second];
    const double ac = x_axis ? a.min_x + a.max_x : a.min_y + a.max_y;
    const double bc = x_axis ? b.min_x + b.max_x : b.min_y + b.max_y;
    if (ac != bc) return ac < bc;
    return a.order < b.order;
  });
  const auto middle = indices.begin() + static_cast<std::ptrdiff_t>(indices.size() / 2);
  result->left = build_bvh(segments, {indices.begin(), middle});
  result->right = build_bvh(segments, {middle, indices.end()});
  return result;
}

double aabb_distance_squared(Point point, const Bounds& bounds) {
  const double dx = point.x < bounds.min_x ? bounds.min_x - point.x
      : point.x > bounds.max_x ? point.x - bounds.max_x : 0.0;
  const double dy = point.y < bounds.min_y ? bounds.min_y - point.y
      : point.y > bounds.max_y ? point.y - bounds.max_y : 0.0;
  return dx * dx + dy * dy;
}

double nearest_distance_squared(Point point, const BvhNode& node,
                                const std::vector<FlatSegment>& segments,
                                double best = std::numeric_limits<double>::infinity()) {
  if (aabb_distance_squared(point, node.bounds) >= best) return best;
  if (!node.segments.empty()) {
    for (const auto index : node.segments)
      best = std::min(best, segment_distance_squared(
          point, segments[index].start, segments[index].end));
    return best;
  }
  const BvhNode* first = node.left.get();
  const BvhNode* second = node.right.get();
  if (!first) return second ? nearest_distance_squared(point, *second, segments, best) : best;
  if (!second) return nearest_distance_squared(point, *first, segments, best);
  if (aabb_distance_squared(point, first->bounds) >
      aabb_distance_squared(point, second->bounds)) std::swap(first, second);
  best = nearest_distance_squared(point, *first, segments, best);
  return nearest_distance_squared(point, *second, segments, best);
}

bool inside_closed(Point point, const InputField& field) {
  int winding{};
  int crossings{};
  for (const auto& segment : field.closed_segments) {
    const bool upward = segment.start.y <= point.y && segment.end.y > point.y;
    const bool downward = segment.end.y <= point.y && segment.start.y > point.y;
    if (!upward && !downward) continue;
    const double x = segment.start.x + (point.y - segment.start.y) *
        (segment.end.x - segment.start.x) /
        (segment.end.y - segment.start.y);
    if (x > point.x) {
      ++crossings;
      winding += upward ? 1 : -1;
    }
  }
  return field.fill_rule == FillRule::even_odd ? crossings % 2 != 0 : winding != 0;
}

double field_lower_bound(Point point, const InputField& field, double radius,
                         std::optional<bool> known_inside) {
  double result = std::numeric_limits<double>::infinity();
  if (field.closed) {
    const double squared = aabb_distance_squared(point, field.closed->bounds);
    if (known_inside && !*known_inside)
      result = std::sqrt(squared);
    else if (!known_inside && squared > 0.0)
      result = std::sqrt(squared);
    else
      result = -std::numeric_limits<double>::infinity();
  }
  if (field.open)
    result = std::min(result,
        std::sqrt(aabb_distance_squared(point, field.open->bounds)) - radius);
  return result;
}

double field_distance(Point point, const InputField& field, double radius,
                      std::optional<bool> known_inside = std::nullopt) {
  double result = std::numeric_limits<double>::infinity();
  if (field.closed) {
    const double distance = std::sqrt(nearest_distance_squared(
        point, *field.closed, field.closed_segments));
    const bool inside = known_inside.value_or(inside_closed(point, field));
    result = inside ? -distance : distance;
  }
  if (field.open) {
    result = std::min(result, std::sqrt(nearest_distance_squared(
        point, *field.open, field.open_segments)) - radius);
  }
  return result;
}

double blend_distance(Point point, const std::vector<InputField>& fields,
                      double distance, double strength,
                      const GenerateEvaluationContext& context,
                      std::uint32_t sample,
                      const std::vector<unsigned char>* known_inside = nullptr) {
  const double local_distance = std::clamp(context.value(core::kGenerateDistance, distance, point, sample), 0.0, 1e9);
  const double local_strength = std::clamp(context.value(core::kGenerateStrength, strength, point, sample), 0.0, 100.0);
  const double radius = local_distance * 0.5;
  const double smoothing = local_distance * local_strength / 100.0;
  double first = std::numeric_limits<double>::infinity();
  double second = std::numeric_limits<double>::infinity();
  std::uint64_t source = std::numeric_limits<std::uint64_t>::max();
  double source_distance = std::numeric_limits<double>::infinity();
  const auto accept_source = [&] {
    if (source_distance < first) {
      second = first;
      first = source_distance;
    } else if (source_distance < second) {
      second = source_distance;
    }
  };
  for (std::size_t field_index = 0; field_index < fields.size(); ++field_index) {
    const auto& field = fields[field_index];
    if (source != std::numeric_limits<std::uint64_t>::max() &&
        field.logical_source != source) {
      accept_source();
      source_distance = std::numeric_limits<double>::infinity();
    }
    source = field.logical_source;
    const auto inside = known_inside && field_index < known_inside->size()
        ? std::optional<bool>{(*known_inside)[field_index] != 0}
        : std::nullopt;
    // Once two logical sources are known, a source whose conservative AABB
    // lower bound cannot enter that pair does not need a BVH traversal.
    const double limit = std::min(source_distance, second);
    if (field_lower_bound(point, field, radius, inside) < limit)
      source_distance = std::min(source_distance,
          field_distance(point, field, radius, inside));
  }
  if (source != std::numeric_limits<std::uint64_t>::max()) accept_source();
  return std::isfinite(second)
      ? compact_smooth_minimum(first, second, smoothing) : first;
}

void append_segment(Point start, Point end, std::vector<FlatSegment>& target,
                    std::size_t& count, std::size_t maximum) {
  if (++count > maximum) throw std::overflow_error("flattened SDF input");
  target.push_back({start, end, std::min(start.x, end.x),
                    std::min(start.y, end.y), std::max(start.x, end.x),
                    std::max(start.y, end.y), count});
}

void flatten_cubic(Point start, Point c1, Point c2, Point end,
                   double tolerance_squared, std::vector<FlatSegment>& target,
                   std::size_t& count, std::size_t maximum) {
  const auto is_flat = [&](const std::array<Point, 4>& p) {
    return std::max(segment_distance_squared(p[1], p[0], p[3]),
                    segment_distance_squared(p[2], p[0], p[3])) <= tolerance_squared;
  };
  const auto emit_piece = [&](const std::array<Point, 4>& p) {
    append_segment(p[0], p[3], target, count, maximum);
    return true;
  };
  point_math::subdivide_cubic(std::array{start, c1, c2, end}, 0, 18, true, is_flat, emit_piece);
}

std::optional<Bounds> path_control_bounds(const std::vector<SdfBlendInput>& input) {
  std::optional<Bounds> result;
  for (const auto& source : input) {
    for (const auto& element : source.path.elements) {
      const int count = element.verb == core::PathVerb::cubic ? 3
          : element.verb == core::PathVerb::quadratic ? 2
          : (element.verb == core::PathVerb::move ||
             element.verb == core::PathVerb::line ? 1 : 0);
      for (int index = 0; index < count; ++index) {
        const Point point = element.points[index];
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) return {};
        if (!result) result = Bounds{point.x, point.y, point.x, point.y};
        else extend(*result, point);
      }
    }
  }
  return result;
}

Grid make_grid(Bounds bounds, double cell_size, double padding) {
  const double min_x = bounds.min_x - padding;
  const double min_y = bounds.min_y - padding;
  const double max_x = bounds.max_x + padding;
  const double max_y = bounds.max_y + padding;
  for (int attempt = 0; attempt < 8; ++attempt) {
    const auto min_column = static_cast<long long>(std::floor(min_x / cell_size));
    const auto min_row = static_cast<long long>(std::floor(min_y / cell_size));
    const auto max_column = static_cast<long long>(std::ceil(max_x / cell_size));
    const auto max_row = static_cast<long long>(std::ceil(max_y / cell_size));
    const auto width = static_cast<std::size_t>(max_column - min_column + 1);
    const auto height = static_cast<std::size_t>(max_row - min_row + 1);
    if (width >= 2 && height >= 2 && width <= kMaximumGridDimension &&
        height <= kMaximumGridDimension && width <= kMaximumGridPoints / height) {
      return {min_column * cell_size, min_row * cell_size,
              cell_size, width, height};
    }
    const double scale = std::max({
        static_cast<double>(width) / kMaximumGridDimension,
        static_cast<double>(height) / kMaximumGridDimension,
        std::sqrt(static_cast<double>(width) * height / kMaximumGridPoints)});
    cell_size *= scale * 1.001;
  }
  throw std::overflow_error("SDF grid");
}

}  // namespace

double closed_boundary_distance(Point point, const InputField& field) {
  return field.closed ? std::sqrt(nearest_distance_squared(
      point, *field.closed, field.closed_segments)) : std::numeric_limits<double>::infinity();
}

double compact_smooth_minimum(double first, double second,
                              double smoothing) noexcept {
  const double nearest = std::min(first, second);
  if (smoothing <= 0.0) return nearest;
  const double difference = std::abs(first - second);
  if (difference >= smoothing) return nearest;
  const double falloff = 1.0 - difference / smoothing;
  return nearest - smoothing * std::pow(falloff, 3) * (2.0 - falloff) / 4.0;
}

SdfData flatten_inputs(const std::vector<SdfBlendInput>& input, double tolerance,
                       std::size_t max_flattened_segments) {
  SdfData result;
  std::size_t count{};
  for (const auto& source : input) {
    const auto& path = source.path;
    InputField field;
    field.logical_source = source.logical_source;
    field.fill_rule = path.fill_rule;
    Point cursor{}, contour_start{};
    bool active{};
    bool has_segment{};
    std::size_t contour_segment_begin{};
    for (const auto& element : path.elements) {
      if (element.verb == core::PathVerb::move) {
        cursor = contour_start = element.points[0];
        active = true;
        has_segment = false;
        contour_segment_begin = field.open_segments.size();
      } else if (element.verb == core::PathVerb::line && active) {
        // Until Close is seen this segment is provisionally open. Closed
        // contours are moved as one group when their Close verb arrives.
        append_segment(cursor, element.points[0], field.open_segments,
                       count, max_flattened_segments);
        cursor = element.points[0];
        has_segment = true;
      } else if (element.verb == core::PathVerb::quadratic && active) {
        const Point control = element.points[0], end = element.points[1];
        const Point control1{cursor.x + (control.x - cursor.x) * (2.0 / 3.0),
                             cursor.y + (control.y - cursor.y) * (2.0 / 3.0)};
        const Point control2{end.x + (control.x - end.x) * (2.0 / 3.0),
                             end.y + (control.y - end.y) * (2.0 / 3.0)};
        flatten_cubic(cursor, control1, control2, end,
                      tolerance * tolerance, field.open_segments, count,
                      max_flattened_segments);
        cursor = end;
        has_segment = true;
      } else if (element.verb == core::PathVerb::cubic && active) {
        flatten_cubic(cursor, element.points[0], element.points[1], element.points[2],
                      tolerance * tolerance, field.open_segments, count,
                      max_flattened_segments);
        cursor = element.points[2];
        has_segment = true;
      } else if (element.verb == core::PathVerb::close && active && has_segment) {
        field.closed_segments.insert(field.closed_segments.end(),
            std::make_move_iterator(field.open_segments.begin() +
                static_cast<std::ptrdiff_t>(contour_segment_begin)),
            std::make_move_iterator(field.open_segments.end()));
        field.open_segments.erase(field.open_segments.begin() +
            static_cast<std::ptrdiff_t>(contour_segment_begin),
            field.open_segments.end());
        if (cursor != contour_start)
          append_segment(cursor, contour_start, field.closed_segments,
                         count, max_flattened_segments);
        active = false;
      }
    }
    if (field.closed_segments.empty() && field.open_segments.empty()) continue;
    std::vector<std::size_t> closed_indices(field.closed_segments.size());
    std::iota(closed_indices.begin(), closed_indices.end(), 0);
    std::vector<std::size_t> open_indices(field.open_segments.size());
    std::iota(open_indices.begin(), open_indices.end(), 0);
    field.closed = build_bvh(field.closed_segments, std::move(closed_indices));
    field.open = build_bvh(field.open_segments, std::move(open_indices));
    const auto append_bounds = [&](const std::vector<FlatSegment>& segments) {
      for (const auto& segment : segments) {
        if (!result.bounds) result.bounds = Bounds{segment.min_x, segment.min_y,
            segment.max_x, segment.max_y};
        else {
          extend(*result.bounds, {segment.min_x, segment.min_y});
          extend(*result.bounds, {segment.max_x, segment.max_y});
        }
      }
    };
    append_bounds(field.closed_segments);
    append_bounds(field.open_segments);
    result.fields.push_back(std::move(field));
  }
  std::ranges::stable_sort(result.fields, {}, &InputField::logical_source);
  return result;
}

SampledGrid sample_grid(const Grid& grid, const std::vector<InputField>& fields,
                        double distance, double strength,
                        const GenerateEvaluationContext& context) {
  SampledGrid result;
  result.values.assign(grid.width * grid.height,
                       std::numeric_limits<double>::quiet_NaN());
  result.active_cells.assign((grid.width - 1) * (grid.height - 1), 0);
  std::vector<unsigned char> active_points(result.values.size(), 0);
  const bool spatial_fields = context.parameter_influence || context.parameter_value;
  const double maximum_distance = context.maximum_value ? std::clamp(context.maximum_value(core::kGenerateDistance, distance), 0.0, 1e9) : distance;
  const double maximum_strength = context.maximum_value ? std::clamp(context.maximum_value(core::kGenerateStrength, strength), 0.0, 100.0) : strength;
  std::uint32_t sample{};
  for (std::size_t tile_row = 0; tile_row + 1 < grid.height;
       tile_row += kTileCells) {
    const std::size_t end_row = std::min(tile_row + kTileCells, grid.height - 1);
    for (std::size_t tile_column = 0; tile_column + 1 < grid.width;
         tile_column += kTileCells) {
      const std::size_t end_column =
          std::min(tile_column + kTileCells, grid.width - 1);
      const Point center{grid.origin_x + (tile_column + end_column) *
                                         grid.cell_size * 0.5,
                         grid.origin_y + (tile_row + end_row) *
                                         grid.cell_size * 0.5};
      const double half_diagonal = grid.cell_size * std::hypot(
          static_cast<double>(end_column - tile_column),
          static_cast<double>(end_row - tile_row)) * 0.5;
      const double margin = half_diagonal + grid.cell_size * 1.0e-9;
      bool active{};
      if (spatial_fields) {
        // Interval bounds include Value arithmetic beyond the authored value.
        // The hard and maximally expanded envelopes are
        // 1-Lipschitz, so a tile outside both possible zero sets is safe to
        // reject without evaluating every lattice point in the document.
        const GenerateEvaluationContext uniform_context;
        const double expanded = blend_distance(
            center, fields, maximum_distance, maximum_strength, uniform_context, sample++);
        const double hard = blend_distance(
            center, fields, 0.0, 0.0, uniform_context, sample++);
        active = expanded <= margin && hard >= -margin;
      } else {
        const double center_distance = blend_distance(
            center, fields, distance, strength, context, sample++);
        active = std::abs(center_distance) <= margin;
      }
      if (!active) continue;
      for (std::size_t row = tile_row; row < end_row; ++row) {
        for (std::size_t column = tile_column; column < end_column; ++column) {
          result.active_cells[row * (grid.width - 1) + column] = 1;
          active_points[row * grid.width + column] = 1;
          active_points[row * grid.width + column + 1] = 1;
          active_points[(row + 1) * grid.width + column] = 1;
          active_points[(row + 1) * grid.width + column + 1] = 1;
        }
      }
    }
  }
  struct Crossing final { double x{}; int winding{}; std::size_t order{}; };
  // Rows sample independently. Each starts at the sample identity the row-major walk would
  // reach it with, so Fields see the same identities as a serial evaluation.
  std::vector<std::uint32_t> row_samples(grid.height);
  std::size_t active_count{};
  for (std::size_t row = 0; row < grid.height; ++row) {
    row_samples[row] = sample;
    const auto first = active_points.begin() + static_cast<std::ptrdiff_t>(row * grid.width);
    const auto count = static_cast<std::uint32_t>(std::count(first, first + static_cast<std::ptrdiff_t>(grid.width), 1));
    sample += count;
    active_count += count;
  }
  std::size_t closed_segments{};
  for (const auto& field : fields) closed_segments += field.closed_segments.size();
  core::parallel_work(grid.height, active_count * 64 * fields.size() + grid.height * closed_segments,
      [&](std::size_t row) {
    const auto row_offset = row * grid.width;
    if (row_samples[row] == (row + 1 < grid.height ? row_samples[row + 1] : sample)) return;
    auto row_sample = row_samples[row];
    const double y = grid.origin_y + row * grid.cell_size;
    std::vector<std::vector<Crossing>> crossings(fields.size());
    for (std::size_t field_index = 0; field_index < fields.size(); ++field_index) {
      auto& row_crossings = crossings[field_index];
      for (const auto& segment : fields[field_index].closed_segments) {
        const bool upward = segment.start.y <= y && segment.end.y > y;
        const bool downward = segment.end.y <= y && segment.start.y > y;
        if (!upward && !downward) continue;
        row_crossings.push_back({segment.start.x + (y - segment.start.y) *
            (segment.end.x - segment.start.x) /
            (segment.end.y - segment.start.y), upward ? 1 : -1,
            segment.order});
      }
      std::ranges::sort(row_crossings, [](const Crossing& first,
                                         const Crossing& second) {
        return first.x != second.x ? first.x < second.x
                                   : first.order < second.order;
      });
    }
    std::vector<std::size_t> crossing_indices(fields.size());
    std::vector<int> remaining_crossings(fields.size());
    std::vector<int> remaining_winding(fields.size());
    for (std::size_t field_index = 0; field_index < fields.size(); ++field_index) {
      remaining_crossings[field_index] =
          static_cast<int>(crossings[field_index].size());
      for (const auto& crossing : crossings[field_index])
        remaining_winding[field_index] += crossing.winding;
    }
    std::vector<unsigned char> inside(fields.size());
    for (std::size_t column = 0; column < grid.width; ++column) {
      const double x = grid.origin_x + column * grid.cell_size;
      for (std::size_t field_index = 0; field_index < fields.size(); ++field_index) {
        const auto& row_crossings = crossings[field_index];
        auto& crossing_index = crossing_indices[field_index];
        while (crossing_index < row_crossings.size() &&
               row_crossings[crossing_index].x <= x) {
          --remaining_crossings[field_index];
          remaining_winding[field_index] -=
              row_crossings[crossing_index].winding;
          ++crossing_index;
        }
        inside[field_index] = fields[field_index].closed &&
            (fields[field_index].fill_rule == FillRule::even_odd
                ? remaining_crossings[field_index] % 2 != 0
                : remaining_winding[field_index] != 0);
      }
      const auto index = row_offset + column;
      if (!active_points[index]) continue;
      result.values[index] = blend_distance(
          {x, y}, fields, distance, strength, context, row_sample++, &inside);
    }
  });
  return result;
}

}  // namespace sdf_detail

GenerateResult evaluate_sdf_blend(const std::vector<core::CanonicalPath>& input,
                                  const core::GenerateModifierIntent& intent,
                                  std::size_t max_output_segments,
                                  const GenerateEvaluationContext& context) {
  std::vector<SdfBlendInput> sources;
  sources.reserve(input.size());
  for (std::size_t index = 0; index < input.size(); ++index)
    sources.push_back({input[index], static_cast<std::uint64_t>(index)});
  return evaluate_sdf_blend(sources, intent, max_output_segments, context);
}

GenerateResult evaluate_sdf_blend(const std::vector<SdfBlendInput>& input,
                                  const core::GenerateModifierIntent& intent,
                                  std::size_t max_output_segments,
                                  const GenerateEvaluationContext& context) {
  GenerateResult failure;
  const double maximum_distance = std::max(.001, context.maximum_value ? std::clamp(context.maximum_value(core::kGenerateDistance, intent.distance), 0.0, 1e9) : intent.distance);
  const double maximum_strength = context.maximum_value ? std::clamp(context.maximum_value(core::kGenerateStrength, intent.strength), 0.0, 100.0) : intent.strength;
  if (input.empty() || !std::isfinite(intent.distance) || intent.distance < 0.0 ||
      !std::isfinite(intent.strength) || intent.strength < 0.0 ||
      intent.strength > 100.0) return failure;
  if (input.size() > 64) {
    failure.overflow = true;
    return failure;
  }
  std::size_t input_segments{};
  for (const auto& source : input)
    input_segments += static_cast<std::size_t>(std::ranges::count_if(
        source.path.elements, [](const core::PathElement& element) {
          return element.verb != core::PathVerb::move &&
              element.verb != core::PathVerb::close;
        }));
  if (input_segments > 10'000) {
    failure.overflow = true;
    return failure;
  }
  try {
    const auto control_bounds = sdf_detail::path_control_bounds(input);
    if (!control_bounds) return failure;
    const double extent = std::max(control_bounds->max_x - control_bounds->min_x,
                                   control_bounds->max_y - control_bounds->min_y);
    const bool interactive =
        context.quality == core::EvaluationQuality::interactive;
    const double cells_per_distance = interactive ? 6.0 : 32.0;
    const double cells_per_extent = interactive ? 96.0 : 512.0;
    const double desired_cell = std::min(
        maximum_distance / cells_per_distance,
        extent > 0.0 ? extent / cells_per_extent
                     : maximum_distance / cells_per_distance);
    if (!std::isfinite(desired_cell) || desired_cell <= 0.0) return failure;
    const double smoothing = maximum_distance * maximum_strength / 100.0;
    const double base_padding = maximum_distance * 0.5 + smoothing * 0.25;
    auto grid = sdf_detail::make_grid(*control_bounds, desired_cell,
                                      base_padding + desired_cell * 2.0);
    if (grid.cell_size > desired_cell * 4.0)
      throw std::overflow_error("SDF grid resolution");
    auto data = sdf_detail::flatten_inputs(
        input, grid.cell_size * 0.25, std::max<std::size_t>(max_output_segments, 100'000));
    if (!data.bounds || data.fields.empty()) return failure;
    // Re-align to flattened bounds just as the TypeScript reference does.
    grid = sdf_detail::make_grid(*data.bounds, grid.cell_size,
                                 base_padding + grid.cell_size * 2.0);
    const auto sampled = sdf_detail::sample_grid(
        grid, data.fields, intent.distance, intent.strength, context);
    auto contours = sdf_detail::marching_contours(grid, sampled);
    return sdf_detail::contours_to_result(
        std::move(contours), grid.cell_size, max_output_segments);
  } catch (const std::overflow_error&) {
    failure.overflow = true;
    return failure;
  } catch (const std::exception&) {
    return failure;
  }
}

}  // namespace vecto::geometry
