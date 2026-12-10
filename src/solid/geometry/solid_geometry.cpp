#include "solid/geometry/solid_geometry.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace vecto::solid {
bool uses_surface_basis(const core::SolidIntent& intent) noexcept {
  return !(intent.mode==core::SolidMode::extrude && intent.bevel_radius==0);
}

core::SolidIntent solid_geometry_fields(core::SolidIntent intent) noexcept {
  intent.owner={}; // Appearance and identity changes must not invalidate geometry.
  intent.material={};
  intent.ao={};
  return intent;
}

Mesh make_solid_mesh(const core::CanonicalPath& path, const core::SolidIntent& intent, double tolerance,
                     const SurfaceBasis* basis) {
  Mesh mesh;
  if (!uses_surface_basis(intent))
    mesh=extrude(path,intent.depth,tolerance,intent.direction,intent.smoothing,
                 intent.angle_limit ? intent.smoothing_angle : 180);
  else if (basis) mesh=make_surface(*basis,intent);
  else mesh=make_surface(make_surface_basis(path,tolerance),intent);
  if (mesh.triangles.empty()) throw std::runtime_error("Solid has no closed filled area");
  return mesh;
}
std::optional<core::SolidDepthRange> solid_mesh_depth_range(const core::CanonicalPath& path,
                                                            const core::SolidIntent& intent) {
  if (!uses_surface_basis(intent)) return core::solid_depth_range(intent);
  try {
    const auto mesh=make_solid_mesh(path,intent);
    core::SolidDepthRange range{std::numeric_limits<double>::infinity(),-std::numeric_limits<double>::infinity()};
    for (const auto& p:mesh.vertices) {range.front=std::min(range.front,double(p.z));range.back=std::max(range.back,double(p.z));}
    return range;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}
} // namespace vecto::solid
