#include "cloner_placement_evaluator.hpp"
#include "seeded_random.hpp"
#include "point_distribution.hpp"
#include "distribution_layout.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/spatial.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {

using seeded_random::hash32;
using seeded_random::random_unit;

std::uint32_t stable_identity(std::string_view value) noexcept {
  std::uint32_t hash = 2166136261u;
  for (const unsigned char character : value) { hash ^= character; hash *= 16777619u; }
  return hash;
}

double single_position(ClonerSingleCopyPosition value) noexcept {
  return value == ClonerSingleCopyPosition::start ? 0.0 :
      value == ClonerSingleCopyPosition::middle ? 0.5 : 1.0;
}

AffineTransform placement(Point point, double rotation = 0.0,
                          Point scale = {1.0, 1.0}) {
  TransformIntent value;
  value.position = point; value.rotation = rotation; value.scale = scale;
  return affine_from(value);
}

AffineTransform common_transform(const PointGenerationIntent& cloner) {
  return placement(cloner.cloner_position, cloner.cloner_rotation,
                   cloner.cloner_scale);
}

double grid_scale(double value, std::uint32_t index, std::uint32_t steps,
                  ClonerGridSpacingMode mode) {
  if (mode == ClonerGridSpacingMode::per_step)
    return std::pow(value, static_cast<double>(index));
  if (steps == 0 || index == 0) return 1.0;
  const double magnitude = std::pow(std::abs(value),
      static_cast<double>(index) / static_cast<double>(steps));
  if (value >= 0.0) return magnitude;
  if (steps % 2 == 1) return index % 2 == 0 ? magnitude : -magnitude;
  return index == steps ? -magnitude : magnitude;
}

double wrap_grid_offset(double coordinate, double offset, double lower, double period) {
  if (offset == 0.0) return coordinate;
  if (period <= 0.0) return coordinate + offset;
  double wrapped = std::fmod(coordinate - lower + std::fmod(offset, period), period);
  if (wrapped < 0.0) wrapped += period;
  return lower + wrapped;
}

std::vector<ReferencePolyline> reference_polylines(
    const Document& document,const std::optional<Uuid>& reference,AffineTransform inv,
    const GeometryReferenceResolver& geometry,EvaluationQuality quality,
    const std::optional<AffineTransform>& reference_frame = {}) {
  if(!reference)return {};
  if(geometry) {
    auto items=geometry(*reference);
    if(reference_frame) {
      // Exact identity avoids numerical drift at fill boundaries when only the
      // reference transform changes. Descendants retain their relative matrices.
      for(auto& item:items)item.world_matrix=item.world_matrix==*reference_frame
          ? AffineTransform{} : compose(inv,item.world_matrix);
      inv={};
    }
    return flatten_point_reference(items,inv,quality);
  }
  const auto* path=document.find_path(*reference);const auto world=document.world_matrix(*reference);
  if(!path||!world)return {};
  DrawItem item;item.path=std::make_shared<CanonicalPath>(make_editable_path(*path));item.world_matrix=reference_frame?AffineTransform{}:*world;
  if(reference_frame)inv={};
  return flatten_point_reference(std::span{&item,1},inv,quality);
}

std::vector<double> cumulative_lengths(const std::vector<Point>& points) {
  std::vector<double> lengths(points.size(), 0.0);
  for (std::size_t index = 1; index < points.size(); ++index)
    lengths[index] = lengths[index - 1] + std::hypot(
        points[index].x - points[index - 1].x,
        points[index].y - points[index - 1].y);
  return lengths;
}

std::pair<Point, double> sample_parameter(const ReferencePolyline& line, double ratio) {
  if (line.points.size() < 2) return {{}, 0.0};
  const double position = std::clamp(ratio, 0.0, 1.0) * (line.points.size() - 1);
  const auto first_index = std::min<std::size_t>(static_cast<std::size_t>(std::floor(position)),
                                                 line.points.size() - 2);
  const double local = position - first_index;
  const auto& first = line.points[first_index];
  const auto& second = line.points[first_index + 1];
  return {{first.x + (second.x - first.x) * local,
           first.y + (second.y - first.y) * local},
          std::atan2(second.y - first.y, second.x - first.x) * 180.0 / std::numbers::pi};
}

std::pair<Point, double> sample_line(const ReferencePolyline& line, double ratio) {
  const auto& lengths = line.lengths;
  if (lengths.empty() || lengths.back() <= 1.0e-12) return {{}, 0.0};
  const double distance = std::clamp(ratio, 0.0, 1.0) * lengths.back();
  auto upper = std::ranges::upper_bound(lengths, distance);
  const std::size_t end = std::clamp<std::size_t>(upper - lengths.begin(), 1, line.points.size() - 1);
  const double span = lengths[end] - lengths[end - 1];
  const double local = span <= 1.0e-12 ? 0.0 : (distance - lengths[end - 1]) / span;
  const auto& first = line.points[end - 1];
  const auto& second = line.points[end];
  return {{first.x + (second.x - first.x) * local,
           first.y + (second.y - first.y) * local},
          std::atan2(second.y - first.y, second.x - first.x) * 180.0 / std::numbers::pi};
}

}  // namespace

std::uint32_t cloner_source_index(const PointGenerationIntent& cloner,
                                  std::uint32_t occurrence,
                                  std::uint32_t source_count) noexcept {
  if (source_count == 0) return 0;
  if (cloner.cloner_source_mode == ClonerSourceMode::iterate)
    return occurrence % source_count;
  return std::min(source_count - 1, static_cast<std::uint32_t>(
      random_unit(cloner.cloner_source_seed, occurrence) * source_count));
}

ClonerPlacementResult evaluate_point_placements(
    const Document& document, const PointGenerationIntent& cloner,
    AffineTransform cloner_inverse, std::span<const Rect>, const PointSourceResolver& points, const GeometryReferenceResolver& geometry, EvaluationQuality quality, double time_seconds) {
  ClonerPlacementResult result;
  const auto common = common_transform(cloner);
  AffineTransform area_frame;
  std::uint32_t path_column{};
  std::size_t row_work{};
  const auto add = [&](AffineTransform transform,
                       std::optional<std::uint32_t> random_identity = std::nullopt,
                       const std::function<AffineTransform(std::uint32_t)>& path_sample = {},
                       SpatialTransformIntent depth = {}) {
    add_depth(depth, cloner.cloner_spatial);
    if (result.transforms.size() >= kMaximumClonerCount) {
      result.warning = "Cloner population exceeds 1000000 occurrences";
      return;
    }
    const bool path_rows = cloner.cloner_distribution == ClonerDistribution::path && result.layout;
    const auto rows = path_rows ? cloner.cloner_rows_count : 1u;
    for (std::uint32_t row = 0; row < rows && result.transforms.size() < kMaximumClonerCount; ++row) {
      auto placed = path_sample ? path_sample(static_cast<std::uint32_t>(result.transforms.size())) : transform;
      if (path_rows) {
        Point delta{row % 2 == 0 ? cloner.cloner_rows_odd_along : cloner.cloner_rows_even_along,
            path_column % 2 == 0 ? cloner.cloner_rows_odd_across : cloner.cloner_rows_even_across};
        delta.y += row * cloner.cloner_rows_spacing;
        if (delta.x != 0 || delta.y != 0) {
          row_work += result.layout->sample_work;
          if (row_work > 32'000'000) { result.warning = "Path row sampling exceeds the interactive work budget"; return; }
          double tangent_delta{};
          const auto point = result.layout->shift({placed.tx, placed.ty}, delta,
              cloner.cloner_rows_wrap, cloner.cloner_rows_wrap, &tangent_delta);
          if (cloner.cloner_path_orientation == ClonerPathOrientation::tangent)
            placed = compose(placement({}, tangent_delta), placed);
          placed.tx = point.x; placed.ty = point.y;
        }
      }
      result.random_indices.push_back(random_identity.value_or(static_cast<std::uint32_t>(result.transforms.size())));
      // Depths stay empty until a clone has depth, so flat Cloners pay nothing.
      if (has_depth(depth) || !result.depths.empty()) {
        result.depths.resize(result.transforms.size());
        result.depths.push_back(depth);
      }
      result.transforms.push_back(compose(area_frame,compose(placed, common)));
    }
    ++path_column;
  };
  if (cloner.cloner_distribution == ClonerDistribution::grid && cloner.cloner_area_shape == ClonerAreaShape::none) {
    const auto count_x = cloner.cloner_grid_count_x;
    const auto count_y = cloner.cloner_grid_count_y;
    if (count_x == 0 && count_y == 0) return result;
    const auto size_z = std::max(1u, cloner.cloner_grid_count_z);
    const auto steps_z = size_z - 1;
    const auto size_x = std::max(1u, count_x), size_y = std::max(1u, count_y);
    const auto steps_x = count_x > 0 ? count_x - 1 : 0;
    const auto steps_y = count_y > 0 ? count_y - 1 : 0;
    struct Entry { std::uint32_t index; double progress; double coordinate; };
    std::vector<Entry> xs, ys;
    for (std::uint32_t index = 0; index < size_x; ++index) {
      const double progress = cloner.cloner_grid_spacing_mode == ClonerGridSpacingMode::end_point
          ? steps_x == 0 ? 0.0 : static_cast<double>(index) / steps_x : index;
      xs.push_back({index, progress, cloner.cloner_grid_spacing.x * progress});
    }
    for (std::uint32_t index = 0; index < size_y; ++index) {
      const double progress = cloner.cloner_grid_spacing_mode == ClonerGridSpacingMode::end_point
          ? steps_y == 0 ? 0.0 : static_cast<double>(index) / steps_y : index;
      ys.push_back({index, progress, cloner.cloner_grid_spacing.y * progress});
    }
    const bool wrap = cloner.cloner_grid_wrap_offsets;
    const auto row_offset = [&](std::size_t y) {
      return y % 2 == 0 ? cloner.cloner_grid_odd_row_x_offset : cloner.cloner_grid_even_row_x_offset;
    };
    const auto column_offset = [&](std::size_t x) {
      return x % 2 == 0 ? cloner.cloner_grid_odd_column_y_offset : cloner.cloner_grid_even_column_y_offset;
    };
    auto origins = std::vector<Point>{}; origins.reserve(xs.size() * ys.size());
    for (std::size_t y = 0; y < ys.size(); ++y) for (std::size_t x = 0; x < xs.size(); ++x)
      origins.push_back({xs[x].coordinate + (wrap ? 0.0 : row_offset(y)) +
              cloner.cloner_grid_x_step.position.x * xs[x].progress + cloner.cloner_grid_y_step.position.x * ys[y].progress,
          ys[y].coordinate + (wrap ? 0.0 : column_offset(x)) +
              cloner.cloner_grid_x_step.position.y * xs[x].progress + cloner.cloner_grid_y_step.position.y * ys[y].progress});
    double min_x = origins.front().x, max_x = min_x, min_y = origins.front().y, max_y = min_y;
    for (const auto& point : origins) { min_x = std::min(min_x, point.x); max_x = std::max(max_x, point.x); min_y = std::min(min_y, point.y); max_y = std::max(max_y, point.y); }
    const auto anchor = cloner.cloner_grid_anchor;
    const double pinned_x = anchor == ClonerGridAnchor::top_left || anchor == ClonerGridAnchor::left || anchor == ClonerGridAnchor::bottom_left ? min_x :
        anchor == ClonerGridAnchor::top_right || anchor == ClonerGridAnchor::right || anchor == ClonerGridAnchor::bottom_right ? max_x : (min_x + max_x) * 0.5;
    const double pinned_y = anchor == ClonerGridAnchor::top_left || anchor == ClonerGridAnchor::top || anchor == ClonerGridAnchor::top_right ? min_y :
        anchor == ClonerGridAnchor::bottom_left || anchor == ClonerGridAnchor::bottom || anchor == ClonerGridAnchor::bottom_right ? max_y : (min_y + max_y) * 0.5;
    // Offset-free bounds keep the anchor and the other parity stationary. The
    // half-cell border preserves the spacing between points across the seam.
    const bool end_point = cloner.cloner_grid_spacing_mode == ClonerGridSpacingMode::end_point;
    const double pitch_x = std::abs(cloner.cloner_grid_spacing.x + cloner.cloner_grid_x_step.position.x) /
        (end_point ? std::max(1u, steps_x) : 1u);
    const double pitch_y = std::abs(cloner.cloner_grid_spacing.y + cloner.cloner_grid_y_step.position.y) /
        (end_point ? std::max(1u, steps_y) : 1u);
    result.transforms.reserve(origins.size());
    auto layout = std::make_shared<DistributionLayout>();
    double base_min_x = std::numeric_limits<double>::infinity(), base_max_x = -base_min_x;
    double base_min_y = base_min_x, base_max_y = -base_min_x;
    for (std::size_t y = 0; y < ys.size(); ++y) for (std::size_t x = 0; x < xs.size(); ++x) {
      auto point = origins[y * xs.size() + x];
      if (!wrap) { point.x -= row_offset(y); point.y -= column_offset(x); }
      base_min_x = std::min(base_min_x, point.x); base_max_x = std::max(base_max_x, point.x);
      base_min_y = std::min(base_min_y, point.y); base_max_y = std::max(base_max_y, point.y);
    }
    layout->lower = {base_min_x - pitch_x * .5 - pinned_x, base_min_y - pitch_y * .5 - pinned_y};
    layout->period = {base_max_x - base_min_x + pitch_x, base_max_y - base_min_y + pitch_y};
    result.layout = layout;
    const auto mode = cloner.cloner_grid_spacing_mode;
    const auto& x_step = cloner.cloner_grid_x_step;
    const auto& y_step = cloner.cloner_grid_y_step;
    const auto& z_step = cloner.cloner_grid_z_step;
    // Z layers stack the XY grid; the stack is centered on the Cloner along Z.
    const auto layer_progress = [&](std::uint32_t layer) {
      return mode == ClonerGridSpacingMode::end_point
          ? steps_z == 0 ? 0.0 : static_cast<double>(layer) / steps_z : static_cast<double>(layer);
    };
    const auto layer_z = [&](std::uint32_t layer) {
      return (cloner.cloner_grid_spacing_z + z_step.spatial.position_z) * layer_progress(layer);
    };
    const double pinned_z = (layer_z(0) + layer_z(steps_z)) * 0.5;
    const std::size_t layer_size = xs.size() * ys.size();
    for (std::uint32_t z = 0; z < size_z && !result.warning; ++z) {
      const double pz = layer_progress(z);
      for (std::size_t y = 0; y < ys.size(); ++y) for (std::size_t x = 0; x < xs.size(); ++x) {
        auto origin = origins[y * xs.size() + x];
        if (wrap) {
          origin.x = wrap_grid_offset(origin.x, row_offset(y), min_x - pitch_x * 0.5, max_x - min_x + pitch_x);
          origin.y = wrap_grid_offset(origin.y, column_offset(x), min_y - pitch_y * 0.5, max_y - min_y + pitch_y);
        }
        if (cloner.cloner_area_placement == ClonerAreaPlacement::random) {
          const auto index = static_cast<std::uint32_t>(z * layer_size + y * xs.size() + x);
          origin = {layout->lower.x + pinned_x + random_unit(cloner.cloner_area_seed, index, 0) * layout->period.x,
                    layout->lower.y + pinned_y + random_unit(cloner.cloner_area_seed, index, 1) * layout->period.y};
        }
        const double px = xs[x].progress;
        const double py = ys[y].progress;
        const auto scale_of = [&](double x_value, double y_value, double z_value) {
          return grid_scale(x_value, xs[x].index, steps_x, mode) *
              grid_scale(y_value, ys[y].index, steps_y, mode) * grid_scale(z_value, z, steps_z, mode);
        };
        SpatialTransformIntent depth;
        depth.position_z = cloner.cloner_grid_spacing_z * pz - pinned_z + x_step.spatial.position_z * px +
            y_step.spatial.position_z * py + z_step.spatial.position_z * pz;
        depth.rotation_x = x_step.spatial.rotation_x * px + y_step.spatial.rotation_x * py +
            z_step.spatial.rotation_x * pz;
        depth.rotation_y = x_step.spatial.rotation_y * px + y_step.spatial.rotation_y * py +
            z_step.spatial.rotation_y * pz;
        depth.scale_z = scale_of(x_step.spatial.scale_z, y_step.spatial.scale_z, z_step.spatial.scale_z);
        add(placement({origin.x - pinned_x + z_step.position.x * pz, origin.y - pinned_y + z_step.position.y * pz},
            x_step.rotation * px + y_step.rotation * py + z_step.rotation * pz,
            {scale_of(x_step.scale.x, y_step.scale.x, z_step.scale.x),
             scale_of(x_step.scale.y, y_step.scale.y, z_step.scale.y)}),
            std::nullopt, {}, depth);
      }
    }
    return result;

  }
  if (cloner.cloner_distribution == ClonerDistribution::radial) {
    const auto count = cloner.cloner_radial_count;
    const double span = cloner.cloner_radial_end_angle - cloner.cloner_radial_start_angle;
    const bool whole = std::abs(span) > 1.0e-12 && std::abs(span / 360.0 - std::round(span / 360.0)) <= 1.0e-12;
    const bool spiral = cloner.cloner_radial_pattern == ClonerRadialPattern::spiral;
    const auto rows = spiral ? 1u : cloner.cloner_rows_count;
    auto layout = std::make_shared<DistributionLayout>();
    layout->kind = DistributionLayout::Kind::radial;
    layout->radial_orientation = cloner.cloner_radial_orientation;
    layout->radii = {cloner.cloner_radial_radius, cloner.cloner_radial_radius_y};
    layout->normal_offset = cloner.cloner_radial_normal_offset;
    configure_layout_rows(*layout, cloner);
    const double pitch = count > 1 ? std::abs(span) / (whole && cloner.cloner_radial_avoid_duplicate ? count : count - 1) : 0;
    layout->lower.x = std::min(cloner.cloner_radial_start_angle, cloner.cloner_radial_end_angle) + cloner.cloner_radial_phase - pitch * .5;
    layout->period.x = whole ? std::abs(span) : std::abs(span) + pitch;
    if (!spiral) result.layout = layout;
    for (std::uint32_t row = 0; row < rows; ++row) for (std::uint32_t index = 0; index < count; ++index) {
      const double ratio = count == 1 ? single_position(cloner.cloner_radial_single_copy) :
          static_cast<double>(index) / (whole && cloner.cloner_radial_avoid_duplicate && !spiral ? count : count - 1);
      double angle = cloner.cloner_radial_start_angle + (spiral ? index * cloner.cloner_spiral_angle : span * ratio) + cloner.cloner_radial_phase +
          (random_unit(cloner.cloner_radial_seed, index, 7) * 2.0 - 1.0) * cloner.cloner_radial_angular_variation;
      double across = row * cloner.cloner_rows_spacing;
      if (!spiral) {
        angle = DistributionLayout::shifted(angle, row % 2 == 0 ? cloner.cloner_rows_odd_along : cloner.cloner_rows_even_along,
            layout->lower.x, layout->period.x, cloner.cloner_rows_wrap);
        across = DistributionLayout::shifted(across, index % 2 == 0 ? cloner.cloner_rows_odd_across : cloner.cloner_rows_even_across,
            layout->lower.y, layout->period.y, cloner.cloner_rows_wrap);
      }
      const double radians = angle * std::numbers::pi / 180.0;
      Point ellipse{std::cos(radians) * cloner.cloner_radial_radius,
                    std::sin(radians) * cloner.cloner_radial_radius_y};
      if (spiral) {
        const double outer = std::max(1e-12, cloner.cloner_radial_radius);
        const double inner = std::clamp(cloner.cloner_spiral_inner_radius / outer, 0.0, 1.0);
        const double scale = cloner.cloner_spiral_equal_area ? std::sqrt(inner * inner + ratio * (1 - inner * inner)) : inner + ratio * (1 - inner);
        ellipse.x *= scale; ellipse.y *= scale;
      }
      const double ray_length = std::hypot(ellipse.x, ellipse.y);
      const Point ray = ray_length > 1.0e-12 ? Point{ellipse.x / ray_length, ellipse.y / ray_length}
                                             : Point{std::cos(radians), std::sin(radians)};
      double orientation{};
      if (cloner.cloner_radial_orientation == ClonerRadialOrientation::radial)
        orientation = ray_length > 1.0e-12 ? std::atan2(ellipse.y, ellipse.x) * 180.0 / std::numbers::pi : angle;
      else if (cloner.cloner_radial_orientation == ClonerRadialOrientation::tangent) {
        const double direction = span < 0.0 ? -1.0 : 1.0;
        orientation = std::atan2(cloner.cloner_radial_radius_y * std::cos(radians) * direction,
                                 -cloner.cloner_radial_radius * std::sin(radians) * direction) * 180.0 / std::numbers::pi;
      }
      if (cloner.cloner_radial_orientation != ClonerRadialOrientation::fixed && cloner.cloner_radial_flip_direction)
        orientation += 180.0;
      add(placement({ellipse.x + ray.x * (cloner.cloner_radial_normal_offset + across),
                     ellipse.y + ray.y * (cloner.cloner_radial_normal_offset + across)}, orientation));
    }
    return result;
  }
  if (cloner.cloner_distribution == ClonerDistribution::point_cloud) {
    const auto reference = cloner.cloner_point_cloud_reference;
    const auto* cloud = reference ? document.point_source(*reference) : nullptr;
    const auto cloud_world = reference ? document.world_matrix(*reference) : std::nullopt;
    if (!cloud || !cloud_world || !cloud->enabled) {
      result.warning = "Cloner Point Cloud reference is missing or unavailable";
      return result;
    }
    const auto relative = compose(cloner_inverse, *cloud_world);
    const auto output = points ? points(*reference) : nullptr;
    const auto* manual = document.find_point_cloud(*reference);
    const std::vector<PointCloudPoint> empty;
    const auto& members = output ? output->points : manual ? manual->points : empty;
    if (output && output->warning) result.warning = output->warning;
    for (const auto& point : members) {
      const auto identity = stable_identity(point.id.text());
      if (cloner.cloner_point_cloud_density < 1.0 &&
          random_unit(cloner.cloner_point_cloud_seed, identity, 300) >=
              cloner.cloner_point_cloud_density)
        continue;
      auto matrix=compose(relative,point_matrix(point));
      if(!cloner.cloner_point_cloud_use_rotation) {
        const double sx=std::hypot(matrix.a,matrix.b),sy=std::hypot(matrix.c,matrix.d);
        matrix.a=sx;matrix.b=0;matrix.c=0;matrix.d=sy;
      }
      add(matrix, identity, {}, point.depth);
      result.attributes.push_back(point);

    }
    return result;
  }
  if (cloner.cloner_distribution == ClonerDistribution::path) {
    const auto reference = cloner.cloner_path_reference;
    auto lines = reference_polylines(document, reference, cloner_inverse, geometry, quality);
    if (lines.empty()) { result.warning = "Cloner reference is missing or has no usable path"; return result; }
    for(auto& line:lines)line.lengths=cumulative_lengths(line.points);
    std::vector<const ReferencePolyline*> selected;
    if (cloner.cloner_path_contour >= 0 &&
        static_cast<std::size_t>(cloner.cloner_path_contour) < lines.size())
      selected.push_back(&lines[static_cast<std::size_t>(cloner.cloner_path_contour)]);
    else for (const auto& line : lines) selected.push_back(&line);
    auto layout = std::make_shared<DistributionLayout>();
    layout->kind = DistributionLayout::Kind::path;
    layout->follow_tangent = cloner.cloner_path_orientation == ClonerPathOrientation::tangent;
    layout->path_anchors = cloner.cloner_path_method == ClonerPathMethod::points;
    layout->normal_offset = cloner.cloner_path_normal_offset;
    layout->range_start = std::min(cloner.cloner_path_start, cloner.cloner_path_end);
    layout->range_end = std::max(cloner.cloner_path_start, cloner.cloner_path_end);
    if (cloner.cloner_path_reverse) { const auto start = layout->range_start; layout->range_start = 1 - layout->range_end; layout->range_end = 1 - start; }
    configure_layout_rows(*layout, cloner);
    layout->path_count = cloner.cloner_path_count;
    layout->path_step = cloner.cloner_path_method == ClonerPathMethod::step ? cloner.cloner_path_step : 0;
    layout->combined_path = selected.size() > 1 && cloner.cloner_path_range_scope == ClonerPathRangeScope::across_contours &&
        !cloner.cloner_path_per_segment && cloner.cloner_path_method != ClonerPathMethod::points;
    for (const auto* line : selected) {
      if (cloner.cloner_path_per_segment)
        for (std::size_t i = 1; i < line->points.size(); ++i)
          layout->add_curve(ReferencePolyline{{line->points[i-1], line->points[i]}, false});
      else layout->add_curve(*line);
    }
    result.layout = layout;
    if (cloner.cloner_rows_count == 0) return result;
    // Absolute timeline sampling keeps scrubbing deterministic and source intent
    // untouched. Use the occurrence identity, including rows, for random speed.
    const auto travel = [&](std::uint32_t member) {
      return time_seconds * (cloner.cloner_path_speed +
          (random_unit(cloner.cloner_path_seed, member, 8) * 2.0 - 1.0) *
              cloner.cloner_path_speed_variation);
    };
    const auto bounded_ratio = [&](double ratio) {
      return cloner.cloner_path_loop ? ratio - std::floor(ratio) : std::clamp(ratio, 0.0, 1.0);
    };
    if (cloner.cloner_path_method == ClonerPathMethod::points) {
      for (const auto* line : selected) {
        std::vector<double> anchor_distances;
        std::size_t vertex{};
        for (const auto anchor : line->anchors) {
          while (vertex + 1 < line->points.size() && line->points[vertex] != anchor) ++vertex;
          anchor_distances.push_back(line->lengths[vertex]);
        }
        for (std::size_t out = 0; out < line->anchors.size(); ++out) {
          const auto index = cloner.cloner_path_reverse ? line->anchors.size() - 1 - out : out;
          const auto before = index ? index - 1 : line->closed ? line->anchors.size() - 1 : 0;
          const auto after = index + 1 < line->anchors.size() ? index + 1 : line->closed ? 0 : index;
          const auto a = line->anchors[before], b = line->anchors[after];
          const double angle = std::atan2(b.y - a.y, b.x - a.x) * 180.0 / std::numbers::pi;
          const auto base = placement(line->anchors[index], layout->follow_tangent ? angle : 0);
          add(base, {}, [&](std::uint32_t member) {
            const double distance = travel(member), total = line->lengths.back();
            if (distance == 0 || total <= 0) return base;
            const auto [point, tangent] = sample_line(*line,
                bounded_ratio((anchor_distances[index] + distance) / total));
            return placement(point, layout->follow_tangent ? tangent : 0);
          });
        }
      }
      return result;
    }
    std::uint32_t identity{};
    const auto emit_line = [&](ReferencePolyline const& input, std::uint32_t count) {
      auto temporary=ReferencePolyline{};
      if(input.lengths.empty()){temporary=input;temporary.lengths=cumulative_lengths(input.points);}
      const auto& line=input.lengths.empty()?temporary:input;
      const auto& lengths = line.lengths;
      if(count>kMaximumClonerCount-result.transforms.size()){result.warning="Path population exceeds 1000000 points";count=static_cast<std::uint32_t>(kMaximumClonerCount-result.transforms.size());}
      const double total = lengths.empty() ? 0.0 : lengths.back();
      for (std::uint32_t index = 0; index < count; ++index, ++identity) {
        double ratio = count == 1 ? single_position(cloner.cloner_path_single_copy) :
            static_cast<double>(index) / (line.closed && (cloner.cloner_path_loop || (cloner.cloner_path_start==0 && cloner.cloner_path_end==1)) ? count : count - 1);
        ratio = cloner.cloner_path_start + (cloner.cloner_path_end - cloner.cloner_path_start) * ratio;
        if (cloner.cloner_path_reverse) ratio = 1.0 - ratio;
        ratio += total > 0.0 ? (cloner.cloner_path_along_offset +
            (random_unit(cloner.cloner_path_seed, identity, 7) * 2.0 - 1.0) *
                cloner.cloner_path_offset_variation) / total : 0.0;
        add({}, {}, [&](std::uint32_t member) {
          const double moving_ratio = bounded_ratio(ratio + (total > 0 ? travel(member) / total : 0));
          auto [point, tangent] = cloner.cloner_path_method == ClonerPathMethod::count
              ? sample_parameter(line, moving_ratio) : sample_line(line, moving_ratio);
          const double radians = tangent * std::numbers::pi / 180.0;
          point.x -= std::sin(radians) * cloner.cloner_path_normal_offset;
          point.y += std::cos(radians) * cloner.cloner_path_normal_offset;
          return placement(point, layout->follow_tangent ? tangent : 0.0);
        });
      }
    };
    if (cloner.cloner_path_per_segment) {
      for (const auto* line : selected) for (std::size_t segment = 1; segment < line->points.size(); ++segment)
        emit_line(ReferencePolyline{{line->points[segment - 1], line->points[segment]}, false},
                  cloner.cloner_path_count);
    } else if (cloner.cloner_path_range_scope == ClonerPathRangeScope::per_contour ||
               selected.size() == 1) {
      for (const auto* line : selected) {
        const auto lengths = cumulative_lengths(line->points);
        const double total = lengths.empty() ? 0.0 : lengths.back();
        const auto count = cloner.cloner_path_method == ClonerPathMethod::step
            ? static_cast<std::uint32_t>(std::min(double(kMaximumClonerCount),std::floor(std::abs(cloner.cloner_path_end - cloner.cloner_path_start) * total / cloner.cloner_path_step)+1))
            : cloner.cloner_path_count;
        emit_line(*line, count);
      }
    } else {
      std::vector<double> contour_lengths;
      double total{};
      for (const auto* line : selected) {
        const auto lengths = cumulative_lengths(line->points);
        total += lengths.empty() ? 0.0 : lengths.back();
        contour_lengths.push_back(total);
      }
      const auto count = cloner.cloner_path_method == ClonerPathMethod::step
          ? static_cast<std::uint32_t>(std::min(double(kMaximumClonerCount),std::floor(std::abs(cloner.cloner_path_end - cloner.cloner_path_start) * total / cloner.cloner_path_step)+1))
          : cloner.cloner_path_count;
      for (std::uint32_t index = 0; index < count && total > 0.0; ++index, ++identity) {
        double ratio = count == 1 ? single_position(cloner.cloner_path_single_copy) :
            static_cast<double>(index) / (cloner.cloner_path_loop ? count : count - 1);
        ratio = cloner.cloner_path_start + (cloner.cloner_path_end - cloner.cloner_path_start) * ratio;
        if (cloner.cloner_path_reverse) ratio = 1.0 - ratio;
        ratio += (cloner.cloner_path_along_offset +
            (random_unit(cloner.cloner_path_seed, identity, 7) * 2.0 - 1.0) *
                cloner.cloner_path_offset_variation) / total;
        add({}, {}, [&](std::uint32_t member) {
          const double distance = bounded_ratio(ratio + travel(member) / total) * total;
          auto found = std::ranges::lower_bound(contour_lengths, distance);
          const auto contour = std::min<std::size_t>(found - contour_lengths.begin(), selected.size() - 1);
          const double before = contour == 0 ? 0.0 : contour_lengths[contour - 1];
          const double span = contour_lengths[contour] - before;
          auto [point, tangent] = sample_line(*selected[contour], span > 0.0 ? (distance - before) / span : 0.0);
          const double radians = tangent * std::numbers::pi / 180.0;
          point.x -= std::sin(radians) * cloner.cloner_path_normal_offset;
          point.y += std::cos(radians) * cloner.cloner_path_normal_offset;
          return placement(point, layout->follow_tangent ? tangent : 0.0);
        });
      }
    }
    return result;
  }

  // Sample the reference's local region, then carry the whole population into
  // generator coordinates. Rotation/scale must not resample an axis-aligned box.
  std::vector<ReferencePolyline> reference;
  if(cloner.cloner_area_shape==ClonerAreaShape::reference) {
    const auto world=cloner.cloner_area_reference?document.world_matrix(*cloner.cloner_area_reference):std::nullopt;
    const auto inv=world?inverse(*world):std::nullopt;
    if(!inv){result.warning="Area reference is missing or its transform is singular";return result;}
    area_frame=cloner_inverse==*inv?AffineTransform{}:compose(cloner_inverse,*world);
    reference=reference_polylines(document,cloner.cloner_area_reference,*inv,geometry,quality,world);
  }
  std::vector<Point> polygon;
  double rx = cloner.cloner_area_radius.x, ry = cloner.cloner_area_radius.y;
  double minimum_x = -rx, maximum_x = rx, minimum_y = -ry, maximum_y = ry;
  if (cloner.cloner_area_shape == ClonerAreaShape::reference) {
    if (reference.empty() || std::ranges::none_of(reference,[](const auto& line){return line.closed;})) { result.warning = "Area reference must be a closed path"; return result; }
    for(const auto& line:reference)if(line.closed)polygon.insert(polygon.end(),line.points.begin(),line.points.end());
    minimum_x = maximum_x = polygon.front().x;
    minimum_y = maximum_y = polygon.front().y;
    for (const auto& point : polygon) {
      minimum_x = std::min(minimum_x, point.x); maximum_x = std::max(maximum_x, point.x);
      minimum_y = std::min(minimum_y, point.y); maximum_y = std::max(maximum_y, point.y);
    }
    rx = (maximum_x - minimum_x) * 0.5; ry = (maximum_y - minimum_y) * 0.5;
  }
  const auto contains = [&](Point point) {
    switch (cloner.cloner_area_shape) {
      case ClonerAreaShape::none: return true;
      case ClonerAreaShape::rectangle: return std::abs(point.x) <= rx && std::abs(point.y) <= ry;
      case ClonerAreaShape::ellipse: return rx > 0.0 && ry > 0.0 && (point.x * point.x / (rx * rx) + point.y * point.y / (ry * ry)) <= 1.0;
      case ClonerAreaShape::circle: return std::hypot(point.x, point.y) <= rx;
      case ClonerAreaShape::donut: { const auto r = std::hypot(point.x, point.y); return r >= cloner.cloner_area_inner_radius && r <= rx; }
      case ClonerAreaShape::hexagon: {
        const double x = std::abs(point.x), y = std::abs(point.y);
        return rx > 0.0 && ry > 0.0 && x <= rx &&
            y <= (x <= rx * 0.5 ? ry : 2.0 * ry * (1.0 - x / rx));
      }
      case ClonerAreaShape::triangle: return point.y >= -ry && point.y <= ry && std::abs(point.x) <= rx * (point.y + ry) / (2.0 * ry);
      case ClonerAreaShape::triangle_inverted: return point.y >= -ry && point.y <= ry && std::abs(point.x) <= rx * (ry - point.y) / (2.0 * ry);
      case ClonerAreaShape::reference: return point_reference_contains(reference,point);
    }
    return false;
  };
  if (rx <= 0.0 || ry <= 0.0) return result;
  auto layout = std::make_shared<DistributionLayout>();
  layout->lower = {minimum_x, minimum_y};
  layout->period = {maximum_x - minimum_x, maximum_y - minimum_y};
  layout->set_frame(area_frame);
  result.layout = layout;
  if (cloner.cloner_area_placement == ClonerAreaPlacement::even) {
    const bool wrap = cloner.cloner_grid_wrap_offsets;
    if (wrap) {
      // Include a half cell beyond each end of the unoffset lattice. Using the
      // raw shape bounds makes samples on opposite edges wrap onto each other.
      const auto envelope = [](double low, double high, double phase, double step) {
        const double first = low + phase + std::max(0.0, std::ceil(-phase / step)) * step;
        const double count = std::max(0.0, std::floor((high - first) / step) + 1.0);
        return std::pair{first - step * 0.5, count * step};
      };
      const auto [left, width] = envelope(minimum_x, maximum_x,
          cloner.cloner_area_phase.x, cloner.cloner_area_spacing.x);
      const auto [top, height] = envelope(minimum_y, maximum_y,
          cloner.cloner_area_phase.y, cloner.cloner_area_spacing.y);
      layout->lower = {left, top}; layout->period = {width, height};
    }
    std::uint32_t emitted{}, lattice_index{}, row{};
    std::uint64_t work{};
    const auto edges=std::max<std::size_t>(1,polygon.size());
    for (double y = minimum_y + cloner.cloner_area_phase.y; y <= maximum_y && emitted <= kMaximumClonerCount; y += cloner.cloner_area_spacing.y, ++row) {
      if(++work>32000000){result.warning="Area sampling work limit reached";return result;}
      const double offset = row % 2 == 0 ? cloner.cloner_area_odd_row_offset : cloner.cloner_area_even_row_offset;
      std::uint32_t column{};
      for (double x = minimum_x + cloner.cloner_area_phase.x; x <= maximum_x && emitted <= kMaximumClonerCount; x += cloner.cloner_area_spacing.x, ++column)
        {
          work+=edges;
          if(work>32000000){result.warning="Area sampling work limit reached";return result;}
          // Identity and parity belong to the underlying lattice, not the packed
          // visible list. Clipping one cell must not change later child sources.
          const auto identity = lattice_index++;
          // Wrap the complete rectangular lattice before shape clipping. Wrapping
          // an already clipped ellipse would carry its empty corners into the fill.
          if (wrap && (x < minimum_x || y < minimum_y)) continue;
          const auto column_offset = column % 2 == 0 ? cloner.cloner_grid_odd_column_y_offset : cloner.cloner_grid_even_column_y_offset;
          const Point point{DistributionLayout::shifted(x, offset, layout->lower.x, layout->period.x, wrap),
              DistributionLayout::shifted(y, column_offset, layout->lower.y, layout->period.y, wrap)};
          if (contains(point)) { add(placement(point), identity); ++emitted; }
        }
    }
    if (result.transforms.size() > kMaximumClonerCount) { result.transforms.clear(); result.warning = "Area population exceeds 1000000 occurrences"; }
    return result;
  }
  double area = 4.0 * rx * ry;
  if (cloner.cloner_area_shape == ClonerAreaShape::reference) {
    area = point_reference_area(reference);
  }
  if (cloner.cloner_area_shape == ClonerAreaShape::ellipse || cloner.cloner_area_shape == ClonerAreaShape::circle)
    area = std::numbers::pi * rx * ry;
  if (cloner.cloner_area_shape == ClonerAreaShape::donut)
    area = std::numbers::pi * (rx * rx - cloner.cloner_area_inner_radius * cloner.cloner_area_inner_radius);
  if (cloner.cloner_area_shape == ClonerAreaShape::hexagon) area = 3.0 * rx * ry;
  if (cloner.cloner_area_shape == ClonerAreaShape::triangle ||
      cloner.cloner_area_shape == ClonerAreaShape::triangle_inverted) area = 2.0 * rx * ry;
  const auto count = cloner.cloner_area_amount == ClonerAreaAmount::count ? cloner.cloner_area_count :
      static_cast<std::uint32_t>(std::clamp(std::round(area * cloner.cloner_area_density / 10000.0), 0.0, static_cast<double>(kMaximumClonerCount)));
  std::uint64_t sample_work{};
  const auto edge_work=std::max<std::size_t>(1,polygon.size());
  bool sampling_budget_exhausted{};
  for (std::uint32_t index = 0; index < count && !sampling_budget_exhausted; ++index) {
    bool accepted{};
    constexpr std::uint32_t maximum_attempts=10000;
    for (std::uint32_t attempt = 0; attempt < maximum_attempts && !accepted; ++attempt) {
      sample_work+=edge_work;
      if(sample_work>32000000){sampling_budget_exhausted=true;break;}
      Point point;
      if (cloner.cloner_area_shape == ClonerAreaShape::ellipse ||
          cloner.cloner_area_shape == ClonerAreaShape::circle) {
        const double radius = std::sqrt(random_unit(cloner.cloner_area_seed, index, 1, attempt));
        const double angle = random_unit(cloner.cloner_area_seed, index, 2, attempt) *
            std::numbers::pi * 2.0;
        point = {std::cos(angle) * rx * radius, std::sin(angle) * ry * radius};
      } else if (cloner.cloner_area_shape == ClonerAreaShape::donut) {
        const double inner = cloner.cloner_area_inner_radius;
        const double radius = std::sqrt(inner * inner + random_unit(
            cloner.cloner_area_seed, index, 1, attempt) * (rx * rx - inner * inner));
        const double angle = random_unit(cloner.cloner_area_seed, index, 2, attempt) *
            std::numbers::pi * 2.0;
        point = {std::cos(angle) * radius, std::sin(angle) * radius};
      } else {
        const std::uint32_t channel = cloner.cloner_area_shape == ClonerAreaShape::rectangle ? 1u : 3u;
        point = {minimum_x + random_unit(cloner.cloner_area_seed, index, channel, attempt) * (maximum_x - minimum_x),
                 minimum_y + random_unit(cloner.cloner_area_seed, index, channel + 1, attempt) * (maximum_y - minimum_y)};
      }
      if (!contains(point)) continue;
      const auto candidate = placement(point);
      add(candidate,index); accepted = true;
    }
    if (!accepted) result.warning = sampling_budget_exhausted
        ? "Area sampling budget was exhausted"
        : "Area sampling could not place the complete population";
  }
  return result;
}

}  // namespace vecto::core
