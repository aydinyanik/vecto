#pragma once

#include "vecto/geometry/generate.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::geometry::sdf_detail {

using core::CanonicalPath;
using core::FillRule;
using core::Point;

struct FlatSegment final {
  Point start{}, end{};
  double min_x{}, min_y{}, max_x{}, max_y{};
  std::size_t order{};
};

struct Bounds final {
  double min_x{}, min_y{}, max_x{}, max_y{};
};

struct BvhNode final {
  Bounds bounds;
  std::vector<std::size_t> segments;
  std::unique_ptr<BvhNode> left;
  std::unique_ptr<BvhNode> right;
};

struct InputField final {
  std::uint64_t logical_source{};
  FillRule fill_rule{FillRule::non_zero};
  std::vector<FlatSegment> closed_segments;
  std::vector<FlatSegment> open_segments;
  std::unique_ptr<BvhNode> closed;
  std::unique_ptr<BvhNode> open;
};

struct Grid final {
  double origin_x{}, origin_y{}, cell_size{};
  std::size_t width{}, height{};
};

struct SampledGrid final {
  std::vector<double> values;
  std::vector<unsigned char> active_cells;
};

struct ContourSample final {
  Point point{};
  std::optional<Point> tangent;
};

struct SdfData final {
  std::vector<InputField> fields;
  std::optional<Bounds> bounds;
};

[[nodiscard]] double compact_smooth_minimum(
    double first, double second, double smoothing) noexcept;

[[nodiscard]] SdfData flatten_inputs(
    const std::vector<SdfBlendInput>& input, double tolerance,
    std::size_t max_flattened_segments);

// Unsigned distance to the closed boundary, using the existing segment BVH.
[[nodiscard]] double closed_boundary_distance(Point point, const InputField& field);

[[nodiscard]] SampledGrid sample_grid(
    const Grid& grid, const std::vector<InputField>& fields,
    double distance, double strength,
    const GenerateEvaluationContext& context);

[[nodiscard]] std::vector<std::vector<ContourSample>> marching_contours(
    const Grid& grid, const SampledGrid& sampled);

[[nodiscard]] GenerateResult contours_to_result(
    std::vector<std::vector<ContourSample>> contours, double cell_size,
    std::size_t max_output_segments);

}  // namespace vecto::geometry::sdf_detail
