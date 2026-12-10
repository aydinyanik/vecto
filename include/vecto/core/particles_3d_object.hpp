#pragma once
// Object particles (particles-3d.md 8.7): the 3D objects nested directly in an appearance
// owner (an Emitter, or a Particle Group that overrides appearance), evaluated at the frame.
// Every Object particle is a copy of one of them. The path tracer renders the copies; the
// particle renderer never reads these records.
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/parametric_3d.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/spatial.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::core {

// One mesh of a nested object: a Solid's fill (extruded, inflated or a parametric 3D
// primitive), or one primitive of a glTF model's node.
struct Particle3DObjectPiece final {
  Uuid owner;               // The object carrying the Solid tag, or the glTF model.
  SpatialMatrix placement;  // The appearance owner's frame from the mesh's local frame.
  // A Solid: its filled area, its tag sampled at the frame and, for a parametric 3D
  // primitive, its parameters (the path is then only the footprint).
  std::shared_ptr<const CanonicalPath> path;
  SolidIntent solid;
  std::shared_ptr<const Parametric3DIntent> parametric_3d;
  // A parametric 3D primitive's resolved Material tag (DrawItem::surface_material).
  std::shared_ptr<const ResolvedSurfaceMaterial> surface_material;
  // A glTF model: its posed frame and the node and primitive this piece draws.
  std::shared_ptr<const GltfFrame> gltf;
  std::size_t gltf_node{};
  std::size_t gltf_primitive{};
  GltfBounds gltf_bounds{};  // The node's meshes in their own frame, before `placement`.
};

struct Particle3DObject final {
  Uuid source;  // The nested object.
  std::vector<Particle3DObjectPiece> pieces;
  // Unique per distinct content: an object whose meshes, materials and placements are
  // unchanged keeps its record, and so its serial, across evaluations.
  std::uint64_t serial{};
};

}  // namespace vecto::core
