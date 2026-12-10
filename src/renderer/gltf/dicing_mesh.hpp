#pragma once
// Diced meshes for the Filament viewport (shader-graph.md SG-007, "Filament viewport"). The
// edge factors come from the shared CPU plan (solid/render/dicing_plan.hpp), so outlines match
// the path tracer's. Every micro-vertex becomes an ordinary vertex of the undisplaced base
// surface (exact barycentric interpolation of its canonical base triangle) with its
// displacement direction as the normal and DisplacementSteps for the finite-difference
// normal; the interpreter packages' vertex stage runs the displacement segment. Value and
// animation edits therefore need no CPU work; only the camera, the Dicing Rate and the mesh
// make a new dicing. Morph targets are interpolated like the other vertex attributes, so the
// GPU morphs the diced mesh; its finite-difference steps keep the rest shape.
#include "geometry.hpp"
#include "vecto/core/gltf_source.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::renderer::gltf {

// Filament dices at four times the Dicing Rate: interactive quality (AGENTS rule 12). The path
// tracer and the final output use the rate itself.
inline constexpr float kFilamentDicingScale = 4.f;

// The camera a mesh is diced for, in Filament world: clip-from-world (column-major), the film
// in physical pixels, the camera position and whether the projection is orthographic.
struct DicingCameraView final {
  std::array<float,16> clip_from_world{};
  std::array<float,3> position{};
  unsigned width{1},height{1};
  bool orthographic{};
  friend bool operator==(const DicingCameraView&,const DicingCameraView&)=default;
};

// One mesh to dice. Instances sharing it list their world-from-local transforms (column-major);
// the finest one sets each edge factor. `rate` is film pixels per micro-edge, with
// kFilamentDicingScale applied; `byte_budget` bounds the diced geometry (the plan raises the
// rate uniformly until it fits).
struct DicingRequest final {
  std::shared_ptr<const core::GltfPrimitive> primitive;
  std::vector<std::array<float,16>> world_from_local;
  float rate{kFilamentDicingScale};
  std::uint64_t byte_budget{~0ull};
};

// A diced mesh on the CPU, ready for Geometry(engine, primitive, normal_uv, steps). Made off
// the engine thread. Empty when the plan does not fit its budget even at one segment per edge.
struct DicedPrimitive final {
  core::GltfPrimitive primitive;
  std::vector<DisplacementSteps> steps;
  float requested_rate{},effective_rate{};
  bool limited_by_memory{},fits{true};
  // Micro-triangles are ordered by base triangle: those of base triangle t are
  // [triangle_offsets[t], triangle_offsets[t + 1]), so index ranges of the base mesh (card
  // partition fragments) map to ranges of the diced mesh. One more entry than base triangles.
  std::vector<std::uint32_t> triangle_offsets;
  // GPU bytes of the diced geometry (vertices, steps, morph targets, triangle and wireframe
  // indices).
  std::size_t bytes{};
};

// GPU bytes per micro-vertex and micro-triangle of a diced Geometry, for the plan's estimate.
inline constexpr std::uint32_t kDicedBytesPerVertex = 152;
inline constexpr std::uint32_t kDicedBytesPerTriangle = 36;
// GPU bytes per micro-vertex and morph target (position delta and tangent frame).
inline constexpr std::uint32_t kDicedBytesPerMorphVertex = 32;

// False in builds without the dicing library (VECTO_GLTF_DICING): meshes draw undiced.
[[nodiscard]] bool dicing_available() noexcept;
[[nodiscard]] DicedPrimitive dice_primitive(const DicingRequest&,const DicingCameraView&);

}  // namespace vecto::renderer::gltf
