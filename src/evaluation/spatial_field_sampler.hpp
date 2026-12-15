#pragma once

#include "scalar_noise_evaluator.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {

// Immutable Field-local frame, prepared once for an entire particle batch.
// Queries are artboard-local document units; canvas layout affects only Canvas noise.
struct SpatialFieldFrame final {
  SpatialMatrix to_local, to_canvas;
};
inline std::optional<SpatialFieldFrame> spatial_field_frame(SpatialMatrix field_to_artboard,
                                                          AffineTransform artboard_to_canvas = {}) {
  const auto inv = inverse(field_to_artboard);
  if (!inv) return {};
  return SpatialFieldFrame{*inv, compose(spatial_matrix(artboard_to_canvas), field_to_artboard)};
}
// The frame of the curve `path` for a Path Field whose world transform is `field_world`.
inline std::optional<SpatialPathFrame> spatial_path_frame(const Document& document, const Uuid& path,
                                                          AffineTransform field_world) {
  const auto placed = spatial_world(document, path);
  const auto flat = document.world_matrix(path);
  const auto field_inverse = inverse(field_world);
  const double unit = std::sqrt(std::abs(field_world.a * field_world.d - field_world.b * field_world.c));
  if (!placed || !flat || !field_inverse || !(unit > 0)) return {};
  const auto& m = placed->m;
  const std::array<double, 3> u{m[0], m[4], m[8]}, v{m[1], m[5], m[9]}, o{m[3], m[7], m[11]};
  const auto dot = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  };
  const double uu = dot(u, u), uv = dot(u, v), vv = dot(v, v), area = uu * vv - uv * uv;
  if (!(area > 0)) return {};
  // Rows dual to the plane's axes ignore height, whatever the plane's scale.
  std::array<double, 3> du{}, dv{}, n{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
  const double normal = std::sqrt(dot(n, n));
  for (int i = 0; i < 3; ++i) {
    du[std::size_t(i)] = (vv * u[std::size_t(i)] - uv * v[std::size_t(i)]) / area;
    dv[std::size_t(i)] = (uu * v[std::size_t(i)] - uv * u[std::size_t(i)]) / area;
    n[std::size_t(i)] /= normal * unit;
  }
  SpatialPathFrame result;
  result.plane_from_world.m = {du[0], du[1], du[2], -dot(du, o), dv[0], dv[1], dv[2], -dot(dv, o),
      n[0], n[1], n[2], -dot(n, o), 0, 0, 0, 1};
  result.field_from_plane = compose(*field_inverse, *flat);
  const std::array<double, 3> w{m[2], m[6], m[10]};
  result.depth = {dot(du, w), dot(dv, w), dot(n, w)};
  return result;
}
inline bool spatial_field_nonpositional(FieldKind kind) noexcept {
  return kind == FieldKind::random || kind == FieldKind::index || kind == FieldKind::time ||
      kind == FieldKind::sound || kind == FieldKind::selection_set || kind == FieldKind::particle_property || kind == FieldKind::point ||
      kind == FieldKind::object || kind == FieldKind::curvature ||
      kind == FieldKind::growth || // samples the artboard XY of each point
      kind == FieldKind::data_source; // reads each member's row
}
// Fields with a true 3D shape. Each 2D formula is this one at local Z = 0.
inline bool spatial_field_has_shape(FieldKind kind) noexcept {
  return kind == FieldKind::linear || kind == FieldKind::radial || kind == FieldKind::ellipse ||
      kind == FieldKind::rectangle;
}
inline double spatial_shape_value(FieldKind kind, Point size, double depth, SpatialPoint local) noexcept {
  const double nx = local.x / size.x, ny = local.y / size.y, nz = local.z / depth;
  double value{};
  switch (kind) {
    case FieldKind::linear:
      value = 0.5 - nx; // Unbounded along local Y and Z.
      break;
    case FieldKind::radial:
      value = 1.0 - std::hypot(local.x, local.y, local.z) / (std::max(size.x, size.y) / 2.0);
      break;
    case FieldKind::ellipse:
      value = 1.0 - 2.0 * std::hypot(nx, ny, nz);
      break;
    case FieldKind::rectangle:
      value = 1.0 - 2.0 * std::max({std::abs(nx), std::abs(ny), std::abs(nz)});
      break;
    default:
      break;
  }
  return std::clamp(value, 0.0, 1.0);
}
inline double spatial_shape_field(const FieldIntent& field, SpatialPoint local) noexcept {
  return spatial_shape_value(field.kind, field.size, field.depth, local);
}
// Maps Field-local XYZ to the volume noise domain; the renderer's Field program uses the same
// mapping as an affine matrix. Depth is the Z span of Bounds mapping.
inline SpatialPoint spatial_noise_domain(const FieldIntent& field, const SpatialFieldFrame& frame,
    SpatialPoint local) noexcept {
  if (field.noise.mapping == ScalarNoiseMapping::object_bounds)
    return {local.x / field.size.x + .5, .5 - local.y / field.size.y, local.z / field.depth + .5};
  const auto q = field.noise.mapping == ScalarNoiseMapping::canvas ? frame.to_canvas.map(local) : local;
  return {q.x / kScalarNoiseObjectUnit, -q.y / kScalarNoiseObjectUnit, q.z / kScalarNoiseObjectUnit};
}
// `domain` holds Field-driven Offset, Scale X/Y and Rotation at this sample.
inline double spatial_noise_field(const FieldIntent& field, const SpatialFieldFrame& frame, SpatialPoint local,
    std::int32_t seed, const ScalarNoiseDomain* domain = nullptr) noexcept {
  const auto q = spatial_noise_domain(field, frame, local);
  const auto value = sample_scalar_noise_volume(field.noise, {q.x, q.y, q.z}, false, seed, domain).value_or(-1.0);
  return std::clamp((value + 1.0) / 2.0, 0.0, 1.0);
}

} // namespace vecto::core
