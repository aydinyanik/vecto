#pragma once
// Solids casting onto 3D particles (particles-3d.md 8.6, P3D-006 C): the 3D Layer's solids and
// glTF meshes as the particle renderer receives them, built from the same gathered objects the
// raster preview and the path tracer render, with the same tessellation.
#include "solid/geometry/solid_mesh.hpp"
#include "vecto/core/spatial.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace vecto::solid {
struct SolidFrameObject;
}

namespace vecto::renderer {

// One solid or glTF primitive: its mesh in its own local space and where that space sits in
// grid space (artboard spatial: absolute 3D Layer coordinates, as the shadow grid's lights).
struct ParticleSolidCaster final {
  std::shared_ptr<const solid::Mesh> mesh;
  core::SpatialMatrix grid_from_local;
  std::array<float, 3> low{}, high{};  // The mesh's local bounds.
  bool receive_shadows{true};          // Off: particle shadows leave its surface (GS-007).
};

struct ParticleSolidCasters final {
  std::vector<ParticleSolidCaster> casters;
  std::uint64_t triangles{};
  // The meshes alone (their identities, in order), and the meshes with their placements.
  std::uint64_t geometry_key{}, key{};
};

// The casters among `objects` (a 3D Layer's gathered solids and glTF primitives): all of them, as
// the path tracer shadows with every object. Meshes come from a process-wide store shared by
// every 3D Layer body; null when there is none. An object whose mesh cannot be built is left out
// (its own renderer reports it).
[[nodiscard]] std::shared_ptr<const ParticleSolidCasters> particle_solid_casters(
    std::span<const solid::SolidFrameObject> objects);

}  // namespace vecto::renderer
