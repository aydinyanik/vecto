#pragma once
// Object particles in the path tracer (SolidInstanceBatch, solid_frame_input.hpp): the unit
// shape of a batch's shapes, and the expansion of a batch into the scene's traced instances.
// The scene builder (solid_scene_cache.cpp) meshes the pieces and owns their materials; nothing
// here allocates, hashes text or touches shared pointers per particle.
#include "scene.hpp"
#include "solid_frame_input.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace vecto::solid {
// One meshed piece of a shape, as the scene builder resolved it.
struct BatchPiece {
  std::shared_ptr<const Mesh> mesh;  // The traced mesh: its vertices bound the shape.
  std::uint32_t mesh_index{};        // In Scene::meshes.
  std::uint32_t material{};          // In Scene::materials.
  bool receive_shadows{true};
  core::SpatialMatrix placement;     // The shape's own frame from mesh-local.
  // How far a surface displaced on the device leaves its vertices, in mesh-local units.
  float reach{};
  // The ray visibility of its object (Instance::visibility_mask, Instance::hidden_rays).
  std::uint8_t visibility_mask{kVisibilityBoth};
  std::uint8_t hidden_rays{};
};
// A shape scaled and centred for its copies: the union box of its pieces' vertices, under
// their placements, is centred on the origin and its longest edge is 1.
struct UnitShape {
  // Row-major 3x4, one per piece: the unit shape from the piece's mesh-local coordinates.
  std::vector<std::array<double, 12>> unit_from_mesh;
  // No point of the unit shape lies farther from its origin.
  double radius{};
};
struct BatchShape {
  std::vector<BatchPiece> pieces;
  std::shared_ptr<const UnitShape> unit;  // Null: the pieces have no extent, nothing is traced.
};
// Unit shapes by the meshes and placements of their pieces: a shape whose pieces are the ones
// of the previous frame is not measured again. Meshes are immutable and shared, so equal
// pointers are equal vertices.
class UnitShapeCache final {
 public:
  // Starts a frame: every shape asked for until `finish` stays cached.
  void begin() noexcept;
  // The unit shape of `pieces`, or null when they have no finite extent.
  [[nodiscard]] std::shared_ptr<const UnitShape> find(std::span<const BatchPiece> pieces);
  // Forgets the shapes no `find` asked for since `begin`.
  void finish();
  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

 private:
  struct Entry {
    std::vector<std::shared_ptr<const Mesh>> meshes;
    std::vector<core::SpatialMatrix> placements;
    std::vector<float> reaches;
    std::shared_ptr<const UnitShape> shape;
    bool used{};
  };
  std::vector<Entry> entries_;
};
// The box, in batch space, that holds every instance `append_batch_instances` appended.
struct BatchBounds {
  Vec3 low{}, high{};
  bool any{};
};
// How many scene instances the batch can add at most: one per particle and piece of its shape.
[[nodiscard]] std::size_t batch_instance_count(const SolidInstanceBatch& batch,
    std::span<const BatchShape> shapes) noexcept;
// Appends one scene instance per particle and piece of its shape. `participant` supplies the
// fields every instance of the batch shares (its primary-composition participant), and
// `identity` the batch's stable identity: an instance's source_id follows from it, the
// particle's identity and the piece, so it is the same in every frame the particle lives.
// Skipped: a particle whose shape is missing or has no pieces, whose placement, tint or opacity
// is not finite, whose opacity is zero, and every piece a placement makes singular.
// A particle a copy's Material reads (SolidShapeInstance::particle) goes to `particles`, in program
// World units (document pixels, as shader_program_shading.hpp program_point), and its instances
// name it.
BatchBounds append_batch_instances(std::vector<Instance>& instances, const SolidInstanceBatch& batch,
    std::span<const BatchShape> shapes, const Instance& participant, std::uint64_t identity,
    std::vector<core::shader::field::FieldParticle>& particles);
// Whether any batch of the request holds a particle.
[[nodiscard]] bool has_batch_instances(const SolidFrameInput& input) noexcept;
}
