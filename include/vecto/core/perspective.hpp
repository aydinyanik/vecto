#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/projective_transform.hpp"
#include "vecto/core/perspective_intent.hpp"

namespace vecto::core {
[[nodiscard]] Uuid perspective_property_owner(const Document&, const Uuid&, std::string_view);
[[nodiscard]] std::optional<ProjectiveTransform> perspective_spatial_axis(
    const Document&, const Uuid&, unsigned axis, std::array<double, 3> offset = {});
[[nodiscard]] std::optional<Rect> perspective_face_bounds(const Document&, const Uuid&);
struct CanonicalPath;
[[nodiscard]] std::shared_ptr<const CanonicalPath> project_perspective_path(
    const std::shared_ptr<const CanonicalPath>& source, const ProjectiveTransform& mapping);
[[nodiscard]] std::optional<ProjectiveTransform> perspective_object_mapping(
    const Document& document, const Uuid& object);
[[nodiscard]] std::optional<Point> perspective_local_to_world(
    const Document& document, const Uuid& object, Point local);
[[nodiscard]] std::optional<Point> perspective_world_to_local(
    const Document& document, const Uuid& object, Point world);

inline ProjectiveTransform projective(AffineTransform m) noexcept {
  return {{m.a, m.c, m.tx, m.b, m.d, m.ty, 0, 0, 1}};
}

struct PerspectivePlaneMapping final {
  Uuid grid, plane;
  ProjectiveTransform plane_to_world;
  ProjectiveTransform world_to_plane;
  // Map ordinary source document-world coordinates to projected world. Keeping
  // this explicit lets every tool retain its native object-local source intent.
  ProjectiveTransform source_world_to_world;
  ProjectiveTransform world_to_source_world;
  std::optional<Rect> face_bounds;
  // Front-facing source coordinates preserve artwork handedness. Free-plane
  // guide bounds follow this derived reversal; authored Facing is independent.
  bool front_u_reversed{};
  std::array<double, 3> spatial_origin{}, spatial_u{}, spatial_v{};
  [[nodiscard]] std::array<double, 3> spatial_point(Point p) const noexcept {
    auto result = spatial_origin;
    for (unsigned i = 0; i < 3; ++i) result[i] += spatial_u[i] * p.x + spatial_v[i] * p.y;
    return result;
  }
};

[[nodiscard]] std::optional<Uuid> perspective_ancestor(
    const Document&, const Uuid&, PerspectiveRole);
// Hidden planes are valid edge-on/back-facing surfaces, not failed rig evaluations.
enum class PerspectivePlaneStatus { unavailable, hidden, visible };
[[nodiscard]] std::optional<PerspectivePlaneMapping> perspective_plane_mapping(
    const Document&, const Uuid& plane, PerspectivePlaneStatus* status = nullptr);
[[nodiscard]] std::string_view perspective_role_name(PerspectiveRole) noexcept;
// Creates the structural, stable plane/face children in the same candidate transaction.
bool initialize_perspective_group(Document&, const Uuid&, PerspectiveIntent);

} // namespace vecto::core
