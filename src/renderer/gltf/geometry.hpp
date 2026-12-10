#pragma once
#include "vecto/core/gltf_source.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
namespace filament { class Engine; class VertexBuffer; class IndexBuffer; class MorphTargetBuffer; }
namespace vecto::renderer::gltf {
// Per vertex of a diced mesh (dicing_mesh.hpp): one micro-edge step along each of two edges of
// its canonical base triangle, as local position deltas (CUSTOM0, CUSTOM1) and UV0 / UV1
// deltas (CUSTOM2 = UV0 step A then B, CUSTOM3 = UV1 step A then B). The interpreter packages'
// vertex stage runs the displacement segment at the vertex and at both steps.
struct DisplacementSteps final {
  std::array<float,4> position_a{},position_b{},uv0{},uv1{};
};
// Per vertex of a Wireframe mesh (docs/features/shader-graph.md 5.3): the corner's barycentric
// coordinates (1, 0, 0), (0, 1, 0) or (0, 0, 1), and 16 + its triangle's hidden-edge bits
// (solid::Mesh::hidden_edges) in w. generate_materials.py's sgFillWireframe reads it.
struct WireCorner final {
  std::array<float,4> value{};
};
// A copy of `source` with one vertex per triangle corner (morph targets too) and its corners'
// WireCorner records. `hidden` holds one byte per triangle, or is empty (every edge shows).
[[nodiscard]] core::GltfPrimitive wire_primitive(const core::GltfPrimitive& source,
                                                 const std::vector<std::uint8_t>& hidden,
                                                 std::vector<WireCorner>& wire);
// Engine-thread owned; destroy only after its outstanding render/upload work retires.
class Geometry final {
 public:
  // `steps`, one per vertex, makes a diced mesh; without them CUSTOM0..3 alias vertex data the
  // packages never read on a base mesh (their `displacement.w` is 0).
  // `wire`, one per vertex of a mesh with one vertex per triangle corner (wire_primitive),
  // feeds the Wireframe node (CUSTOM4); without it CUSTOM4 aliases the vertex color, whose w
  // below 16 reads as no edges.
  Geometry(filament::Engine&,const core::GltfPrimitive&,unsigned normal_uv,
           std::vector<DisplacementSteps> steps={},std::vector<WireCorner> wire={});
  ~Geometry();
  Geometry(const Geometry&)=delete;
  Geometry& operator=(const Geometry&)=delete;
  // Replaces vertex data when topology matches; false requires a new Geometry.
  bool update(const core::GltfPrimitive&,unsigned normal_uv);
  filament::VertexBuffer* vertices() const;
  filament::IndexBuffer* triangles() const;
  filament::IndexBuffer* lines() const;
  filament::MorphTargetBuffer* morphs() const;
  std::size_t triangle_indices() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
