#pragma once
#include "particles_3d_surface_grid.hpp"
#include "vecto/core/particles_3d_frame.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace vecto::core {

// A deforming surface (particles-3d.md 7.4): meshes at rest, each vertex posed like an Object
// table's vertex (object.glsl) by the palette entries and morph weights of the pose words of
// particle_3d_object_pose. The palette poses into the object's own frame.
struct Particle3DSurfaceRig final {
  struct Part final {
    std::uint32_t palette_base{}, weight_base{}, morph_count{}, vertex_base{}, vertex_count{}, piece{};
    bool skinned{};
  };
  std::uint32_t palettes{}, weights{};
  std::vector<Part> parts;
  std::vector<std::array<float, 3>> rest;
  // Per vertex of a skinned part: four palette entries after the part's base, and their weights.
  std::vector<std::array<std::uint16_t, 4>> joints;
  std::vector<std::array<float, 4>> skin;
  // Per part, per morph, per vertex of the part: the position delta.
  std::vector<std::array<float, 3>> morphs;
  std::vector<std::array<std::uint32_t, 3>> triangles;
};

// A posable grid in the GPU grid pool, offsets from its first word. The header (words 0-13 as a
// baked grid's, rewritten by every bake; word 14 the rig section offset; word 15 the most points
// a step's lattice may hold) is followed by the GPU-only words: the distances, two closest-
// triangle buffers (the first holds the final result), the inside-crossing bits and the posed
// vertices (start xyz, end xyz). Then the rig section: vertex, triangle and palette counts,
// morph-weight count, the offsets of the parts, vertices, triangles, palette boxes, posed
// vertices, the two triangle buffers and the crossings, Resolution, the point limit, 1 when the
// surface is closed, the part count. Parts: palette base, 1 when skinned, morph delta offset,
// morph count, weight base, vertex base, vertex count, piece. Vertices: rest xyz, part, four
// 16-bit joints in two words, four weights. Triangles: three vertices and the piece. Palette
// boxes: the low and high corner, at rest, of the vertices each palette entry poses, widened by
// their morph deltas (weights up to one); a box no vertex uses is empty (low above high).
inline constexpr std::uint32_t kSurfaceRigWords = 16, kSurfaceRigPartWords = 8, kSurfaceRigVertexWords = 10,
    kSurfaceRigTriangleWords = 4, kSurfaceRigBoxWords = 6, kSurfacePosedVertexWords = 6;

// The posable grid of `rig` with `resolution` cells along the longest side of each step's
// bounds. nullptr without a triangle.
[[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_posable_surface_grid(const Particle3DSurfaceRig& rig,
    std::uint32_t resolution, std::uint64_t digest);

// The step of posable `grid` under the model's pose words `pose` (kind-3 pose layout): the
// lattice around the start pose's conservative bounds, padded like a baked grid's. nullptr when
// the posed surface has no extent. Throws when the pose does not match the rig.
[[nodiscard]] std::shared_ptr<const Particle3DSurfacePose> particle_3d_surface_pose(const Particle3DSurfaceGrid& grid,
    std::span<const std::uint32_t> pose);

// The rig posed at one end of the step (`which` 0 start, 1 end) under `pose`, as one mesh with a
// piece per rig piece: what the GPU bake reads (the CPU reference).
[[nodiscard]] Particle3DSurfaceMesh particle_3d_posed_rig_mesh(const Particle3DSurfaceRig& rig,
    std::span<const std::uint32_t> pose, unsigned which);

} // namespace vecto::core
