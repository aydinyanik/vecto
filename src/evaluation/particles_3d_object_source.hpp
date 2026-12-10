#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "particles_3d_object_volume.hpp"
#include "particles_3d_surface_grid.hpp"
#include "particles_3d_surface_rig.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {
// True when the Object source `source` is a glTF model (else a 2D branch or Solid).
[[nodiscard]] bool particle_3d_object_model(const Document& document, const Uuid& source);
// The Object-mode birth table (4.2) of the glTF model `source` (kParticleObject* layout in
// particles_3d_frame.hpp): its visible scene meshes at rest, with skin and morph data, and an
// alias table over their triangles (Surface), edges (Edges) or vertices (Vertices), or the
// Volume samples of `volume` inside each node's meshes, bound to nearby vertices. Weights
// are measured in a fixed reference pose (the clip's first frame); the birth kernel corrects
// for the pose at the birth time. nullptr when the source is no glTF model or has nothing to
// birth on. Throws when the table would exceed `maximum_bytes`. Tables are retained across
// frame builds while the model, scene, clip and node visibility are unchanged. With
// `inherit_color` each part carries its Material colour block (particles_3d_object_color.hpp).
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_object_source(const Document& document,
    const Uuid& source, Particle3DObjectEmit emit, const Particle3DObjectVolume& volume, bool inherit_color,
    std::size_t maximum_bytes);
// The pose words of `source` for births in [start, end] document seconds, matching its table:
// the joint/node palette and morph weights at both ends. Returns `previous` when the model is
// static and holds the same pose, nullptr when the source is no glTF model.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_object_pose(const Document& document,
    const Uuid& source, double start, double end, const std::shared_ptr<const Particle3DShapeSource>& previous);
// The glTF model `source` as a surface particles avoid (7.4): `digest` names its visible scene
// meshes as posed at `seconds` (document seconds), and `mesh` builds them in the model's own
// frame, the meshes of each node as one piece. nullopt when the source is no glTF model.
struct Particle3DModelSurface final {
  std::uint64_t digest{};
  std::function<Particle3DSurfaceMesh()> mesh;
};
[[nodiscard]] std::optional<Particle3DModelSurface> particle_3d_model_surface(const Document& document,
    const Uuid& source, double seconds);
// The glTF model `source` as a deforming surface (7.4): `digest` names its visible scene meshes
// (model revision, scene and node visibility, not the pose) and `rig` builds them at rest, the
// meshes of each node as one piece, posed by the pose words of particle_3d_object_pose.
// nullopt when the source is no glTF model.
struct Particle3DModelRig final {
  std::uint64_t digest{};
  std::function<Particle3DSurfaceRig()> rig;
};
[[nodiscard]] std::optional<Particle3DModelRig> particle_3d_model_rig(const Document& document, const Uuid& source);
// A birth entry of a kind-3 table: its part, vertex indices (a triangle, an edge's two or one
// vertex), reference measure (area, length or 1) and centre.
struct Particle3DObjectEntry final {
  std::uint32_t part{};
  std::array<std::uint32_t,3> vertex{};
  double measure{};
  std::array<double,3> centre{};
};
// One rigid mesh (a Solid tag's, 4.2) in the emitter-local frame: positions, vertex normals and
// its entries, all in part 0; for Volume its triangles with the closed surface of each.
struct Particle3DRigidObject final {
  std::vector<std::array<float,3>> positions, normals;
  std::vector<std::array<float,4>> colors; // Linear, per vertex, with Inherit Color (else empty).
  std::vector<Particle3DObjectEntry> entries;
  std::vector<std::array<std::uint32_t,3>> triangles;
  std::vector<std::uint32_t> groups;
};
// The kind-3 table of a rigid mesh: one part on palette entry 0, no skin or morphs. nullptr
// without positive measure (Volume: nothing inside); throws beyond `maximum_bytes`.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_rigid_object_table(Particle3DRigidObject object,
    Particle3DObjectEmit emit, const Particle3DObjectVolume& volume, std::uint64_t digest, std::size_t maximum_bytes);
// The pose of every rigid table: one identity palette entry at both ends, no time span.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_rigid_object_pose();
} // namespace vecto::core
