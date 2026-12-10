#include "vecto/core/evaluator.hpp"
#include "vecto/core/material_mesh_queries.hpp"
#include "vecto/core/point_population.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>

namespace vecto::core {
namespace {

using geometry::point_math::midpoint;

double distance(Point a, Point b) noexcept {
  return std::hypot(a.x - b.x, a.y - b.y);
}

using geometry::point_math::maximum_scale;

double mesh_tolerance(const MaterialMeshOptions& options) noexcept {
  if (options.quality == EvaluationQuality::final) return 0.01;
  const double pixels = options.quality == EvaluationQuality::interactive ? 1.0 : 0.25;
  return pixels / std::max(1.0e-12, maximum_scale(options.local_to_view));
}

using geometry::point_math::orientation;
using geometry::point_math::finite_point;
using geometry::point_math::include_point;

std::shared_ptr<const MaterialParameterMesh> map_mesh_vertices(
    const MaterialParameterMesh& input,
    const std::function<DeformerPointMapResult(Point)>& map,
    const MaterialMeshOptions& options) {
  if (input.indices.size() % 3U != 0U || input.vertices.empty() ||
      input.vertices.size() > options.maximum_vertices ||
      input.indices.size() / 3U > options.maximum_triangles)
    return {};
  auto output = input;
  output.folded = input.folded;
  output.target_bounds = {};
  bool empty = true;
  std::vector<Point> source_positions;
  source_positions.reserve(output.vertices.size());
  for (auto& vertex : output.vertices) {
    source_positions.push_back(vertex.position);
    const auto mapped = map(vertex.position);
    if (!mapped.point || !finite_point(*mapped.point)) return {};
    vertex.position = *mapped.point;
    include_point(output.target_bounds, empty, vertex.position);
  }
  for (std::size_t index = 0; index < output.indices.size(); index += 3U) {
    const auto a = output.indices[index];
    const auto b = output.indices[index + 1U];
    const auto c = output.indices[index + 2U];
    if (a >= output.vertices.size() || b >= output.vertices.size() ||
        c >= output.vertices.size()) return {};
    if (orientation(source_positions[a], source_positions[b], source_positions[c]) *
            orientation(output.vertices[a].position, output.vertices[b].position,
                        output.vertices[c].position) < 0.0)
      output.folded = true;
  }
  output.coverage_valid = !empty;
  return output.coverage_valid
      ? std::make_shared<const MaterialParameterMesh>(std::move(output))
      : std::shared_ptr<const MaterialParameterMesh>{};
}

MaterialParameterMesh make_regular_mesh(Rect domain,
                                        const MaterialMeshOptions& options) {
  const std::size_t desired =
      options.quality == EvaluationQuality::interactive ? 48U : 128U;
  const auto triangle_limit = static_cast<std::size_t>(
      std::sqrt(static_cast<double>(options.maximum_triangles) * 0.5));
  const auto vertex_limit = options.maximum_vertices > 1U
      ? static_cast<std::size_t>(
            std::sqrt(static_cast<double>(options.maximum_vertices))) - 1U
      : 0U;
  const std::size_t cells = std::max<std::size_t>(
      1U, std::min({desired, triangle_limit, vertex_limit}));
  MaterialParameterMesh mesh;
  mesh.rest_domain = domain;
  mesh.vertices.reserve((cells + 1U) * (cells + 1U));
  mesh.indices.reserve(cells * cells * 6U);
  for (std::size_t row = 0; row <= cells; ++row) {
    for (std::size_t column = 0; column <= cells; ++column) {
      const Point point{
          domain.x + domain.width * static_cast<double>(column) / cells,
          domain.y + domain.height * static_cast<double>(row) / cells};
      mesh.vertices.push_back({point, point});
    }
  }
  const auto stride = static_cast<std::uint32_t>(cells + 1U);
  for (std::uint32_t row = 0; row < cells; ++row) {
    for (std::uint32_t column = 0; column < cells; ++column) {
      const auto top_left = row * stride + column;
      const auto top_right = top_left + 1U;
      const auto bottom_left = top_left + stride;
      const auto bottom_right = bottom_left + 1U;
      mesh.indices.insert(mesh.indices.end(),
                          {top_left, top_right, bottom_left,
                           bottom_left, top_right, bottom_right});
    }
  }
  return mesh;
}

struct AdaptiveBuilder final {
  const std::function<DeformerPointMapResult(Point)>& map;
  const MaterialMeshOptions& options;
  double tolerance{};
  MaterialParameterMesh output;
  bool exhausted{};

  std::optional<Point> mapped(Point point) {
    const auto result = map(point);
    if (!result.point || !finite_point(*result.point)) return std::nullopt;
    return result.point;
  }

  void emit(const std::array<MaterialParameterVertex, 3>& triangle) {
    if (output.indices.size() / 3U + 1U > options.maximum_triangles) {
      exhausted = true;
      return;
    }
    const auto first = static_cast<std::uint32_t>(output.vertices.size());
    output.vertices.insert(output.vertices.end(), triangle.begin(), triangle.end());
    output.indices.insert(output.indices.end(), {first, first + 1U, first + 2U});
    const double rest_area = orientation(
        triangle[0].rest_position, triangle[1].rest_position,
        triangle[2].rest_position);
    const double target_area = orientation(
        triangle[0].position, triangle[1].position, triangle[2].position);
    if (rest_area * target_area < 0.0) output.folded = true;
  }

  // `known` holds the corners' mapped positions when the parent already mapped
  // them (as its corners or edge midpoints); the map is pure, so they are reused.
  void subdivide(const std::array<MaterialParameterVertex, 3>& source,
                 std::uint8_t depth,
                 const std::array<Point, 3>* known = nullptr) {
    if (exhausted) return;
    std::array<MaterialParameterVertex, 3> mapped_vertices = source;
    for (std::size_t corner = 0; corner < 3U; ++corner) {
      if (known) {
        mapped_vertices[corner].position = (*known)[corner];
        continue;
      }
      const auto value = mapped(mapped_vertices[corner].position);
      if (!value) {
        exhausted = true;
        return;
      }
      mapped_vertices[corner].position = *value;
    }

    std::array<MaterialParameterVertex, 3> source_midpoints;
    std::array<MaterialParameterVertex, 3> mapped_midpoints;
    double error{};
    for (std::size_t edge = 0; edge < 3U; ++edge) {
      const std::size_t next = (edge + 1U) % 3U;
      source_midpoints[edge] = {
          midpoint(source[edge].position, source[next].position),
          midpoint(source[edge].rest_position, source[next].rest_position)};
      const auto value = mapped(source_midpoints[edge].position);
      if (!value) {
        exhausted = true;
        return;
      }
      mapped_midpoints[edge] = {*value, source_midpoints[edge].rest_position};
      error = std::max(error, distance(
          *value, midpoint(mapped_vertices[edge].position,
                           mapped_vertices[next].position)));
    }
    if (error > tolerance && depth < options.maximum_subdivision) {
      const Point m0 = mapped_midpoints[0].position;
      const Point m1 = mapped_midpoints[1].position;
      const Point m2 = mapped_midpoints[2].position;
      const std::array<Point, 3> first{mapped_vertices[0].position, m0, m2};
      const std::array<Point, 3> second{m0, mapped_vertices[1].position, m1};
      const std::array<Point, 3> third{m2, m1, mapped_vertices[2].position};
      const std::array<Point, 3> middle{m0, m1, m2};
      subdivide({source[0], source_midpoints[0], source_midpoints[2]}, depth + 1U, &first);
      subdivide({source_midpoints[0], source[1], source_midpoints[1]}, depth + 1U, &second);
      subdivide({source_midpoints[2], source_midpoints[1], source[2]}, depth + 1U, &third);
      subdivide({source_midpoints[0], source_midpoints[1], source_midpoints[2]},
                depth + 1U, &middle);
      return;
    }
    // At the deterministic depth ceiling retain the finest finite leaf. The
    // resource guards still reject incomplete meshes; this prevents a local
    // derivative seam from discarding an otherwise valid mapping domain.
    emit(mapped_vertices);
  }
};

}  // namespace

#include "material_mesh_queries.inc"

bool material_transport_eligible(const FillMaterialIntent& material) noexcept {
  // Unified Noise maps through its own selector; the generic one stays dormant.
  // Canvas Noise is document-anchored and bypasses material transport.
  if (material.type == FillMaterialType::noise) return material.noise.mapping != ScalarNoiseMapping::canvas;
  // Other ramp-family mapping settings remain dormant while Free-form is active.
  if (material.type != FillMaterialType::freeform_gradient &&
      material.mapping_space != MappingSpace::object_bounds) return false;
  switch (material.type) {
    case FillMaterialType::linear_gradient:
    case FillMaterialType::radial_gradient:
    case FillMaterialType::conic_gradient:
    case FillMaterialType::diamond_gradient:
    case FillMaterialType::freeform_gradient:
    case FillMaterialType::noise:
    case FillMaterialType::perlin_fbm:
    case FillMaterialType::worley:
      return true;
    case FillMaterialType::solid:
    case FillMaterialType::index_gradient:
    case FillMaterialType::sdf_gradient:
    case FillMaterialType::pattern:
    case FillMaterialType::data_gradient:
    case FillMaterialType::curvature:
    case FillMaterialType::thickness:
    case FillMaterialType::unknown:
      return false;
  }
  return false;
}

bool rebase_untransported_material(
    FillMaterialIntent& material, Rect mapping_bounds,
    AffineTransform source_to_output, AffineTransform* accumulated_rebase) noexcept {
  if (!material_transport_eligible(material) ||
      !is_finite(mapping_bounds.x) || !is_finite(mapping_bounds.y) ||
      !is_finite(mapping_bounds.width) || !is_finite(mapping_bounds.height) ||
      mapping_bounds.width == 0.0 || mapping_bounds.height == 0.0)
    return false;
  // The renderer's own normalization for this family: bounds for ramps, and the
  // fixed 100-unit scale for Object Space Noise (scalar_noise_mapping_transform).
  const AffineTransform bounds_to_parameter = material.type == FillMaterialType::noise
      ? scalar_noise_mapping_transform(material.noise.mapping, mapping_bounds, {})
      : AffineTransform{
            1.0 / mapping_bounds.width, 0.0, 0.0,
            -1.0 / mapping_bounds.height,
            -mapping_bounds.x / mapping_bounds.width,
            (mapping_bounds.y + mapping_bounds.height) / mapping_bounds.height};
  const auto parameter_to_bounds = inverse(bounds_to_parameter);
  const auto output_to_source = inverse(source_to_output);
  if (!parameter_to_bounds || !output_to_source) return false;
  // The renderer still starts with bounds_to_parameter. Conjugating the
  // output-to-source frame through that normalization makes output-local
  // samples resolve to their original undeformed material coordinates.
  const auto rebase = compose(bounds_to_parameter, compose(*output_to_source, *parameter_to_bounds));
  material.mapping_transform = compose(material.mapping_transform, rebase);
  if (accumulated_rebase) *accumulated_rebase = compose(*accumulated_rebase, rebase);
  return true;
}

namespace {

std::shared_ptr<const MaterialParameterMesh> transport_material_parameter_mesh_once(
    const MaterialParameterMesh& input,
    const std::function<DeformerPointMapResult(Point)>& map,
    const MaterialMeshOptions& options) {
  if (input.indices.size() % 3U != 0U || input.vertices.empty()) return {};
  AdaptiveBuilder builder{map, options, mesh_tolerance(options), {}, false};
  builder.output.rest_domain = input.rest_domain;
  builder.output.folded = input.folded;
  for (std::size_t index = 0; index < input.indices.size(); index += 3U) {
    const auto a = input.indices[index];
    const auto b = input.indices[index + 1U];
    const auto c = input.indices[index + 2U];
    if (a >= input.vertices.size() || b >= input.vertices.size() ||
        c >= input.vertices.size()) return {};
    builder.subdivide(
        {input.vertices[a], input.vertices[b], input.vertices[c]}, 0U);
    if (builder.exhausted) return {};
  }
  // Recursive leaves deliberately emit independently. Weld by the stable rest
  // coordinate after refinement so a uint16-indexed Skia mesh can retain the
  // full deterministic triangle budget without cracks or duplicate vertices.
  std::map<std::pair<double, double>, std::uint32_t> welded;
  std::vector<MaterialParameterVertex> compact;
  std::vector<std::uint32_t> compact_indices;
  compact_indices.reserve(builder.output.indices.size());
  for (const auto index : builder.output.indices) {
    const auto& vertex = builder.output.vertices[index];
    const auto key = std::pair{vertex.rest_position.x, vertex.rest_position.y};
    const auto [found, inserted] = welded.emplace(
        key, static_cast<std::uint32_t>(compact.size()));
    if (inserted) compact.push_back(vertex);
    compact_indices.push_back(found->second);
  }
  if (compact.size() > options.maximum_vertices) return {};
  builder.output.vertices = std::move(compact);
  builder.output.indices = std::move(compact_indices);
  bool empty = true;
  for (const auto& vertex : builder.output.vertices)
    include_point(builder.output.target_bounds, empty, vertex.position);
  builder.output.coverage_valid = !empty;
  return builder.output.coverage_valid
      ? std::make_shared<const MaterialParameterMesh>(std::move(builder.output))
      : std::shared_ptr<const MaterialParameterMesh>{};
}

}  // namespace

std::shared_ptr<const MaterialParameterMesh> transport_material_parameter_mesh(
    const MaterialParameterMesh& input,
    const std::function<DeformerPointMapResult(Point)>& map,
    const MaterialMeshOptions& options) {
  if (options.quality != EvaluationQuality::final)
    return map_mesh_vertices(input, map, options);
  return transport_material_parameter_mesh_once(input, map, options);
}

std::shared_ptr<const MaterialParameterMesh> make_material_parameter_mesh(
    Rect local_domain, const std::function<DeformerPointMapResult(Point)>& map,
    const MaterialMeshOptions& options) {
  const double width = std::max(std::abs(local_domain.width), 1.0);
  const double height = std::max(std::abs(local_domain.height), 1.0);
  // A deterministic guard band supplies source coverage for maps that pull
  // material into an unchanged material-only clip.
  constexpr double expansion = 1.0;
  const Rect expanded{local_domain.x - width * expansion,
                      local_domain.y - height * expansion,
                      local_domain.width + 2.0 * width * expansion,
                      local_domain.height + 2.0 * height * expansion};
  // A regular on-screen topology is mapped once per update and rasterized by
  // Ganesh. Explicit final evaluation adaptively refines this seed.
  auto initial = make_regular_mesh(expanded, options);
  if (options.quality != EvaluationQuality::final)
    return map_mesh_vertices(initial, map, options);
  return transport_material_parameter_mesh_once(initial, map, options);
}

}  // namespace vecto::core
