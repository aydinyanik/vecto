#pragma once
// Closed solid meshes from a filled path and its SolidIntent (docs/features/solids-3d.md).
// Meshes are in artboard pixels: X right, Y down, Z away from the default front viewer.
// Direction Both centres the solid on the source plane; Forward rests its back on
// z = 0 and grows it toward the viewer (negative Z).
#include "solid/geometry/solid_mesh.hpp"
#include "solid/geometry/solid_surface.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/solid_scene.hpp"

#include <optional>

namespace vecto::solid {
inline constexpr double kSolidTolerance = 0.03; // Flattening tolerance in artboard pixels.
Mesh extrude(const core::CanonicalPath&, double depth, double tolerance,
             core::SolidDirection = core::SolidDirection::forward,
             core::SolidSmoothing = core::SolidSmoothing::angle, double smoothing_angle = 45);
// True when the intent needs the refined SurfaceBasis (inflate, or a bevel radius > 0).
[[nodiscard]] bool uses_surface_basis(const core::SolidIntent&) noexcept;
// The fields that change the mesh: owner, material and ao reset to defaults (cache keys).
[[nodiscard]] core::SolidIntent solid_geometry_fields(core::SolidIntent) noexcept;
// extrude() for an unbevelled extrusion (angle limit off = 180 degrees), otherwise
// make_surface(basis). Reuses `basis` when given, else builds one.
// Throws std::runtime_error when the path has no closed filled area.
Mesh make_solid_mesh(const core::CanonicalPath&, const core::SolidIntent&,
                     double tolerance = kSolidTolerance, const SurfaceBasis* basis = nullptr);
// The exact page-frame depth range [front, back] of the solid's mesh (what the tracer
// builds). Plain extrusions need no mesh; bevels and pillows build one. nullopt when
// the path has no closed filled area.
[[nodiscard]] std::optional<core::SolidDepthRange> solid_mesh_depth_range(const core::CanonicalPath&,
                                                                          const core::SolidIntent&);
} // namespace vecto::solid
