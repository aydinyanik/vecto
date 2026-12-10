#pragma once

// GAME-012: In Front order inside the mesh attachments a Live Mesh moves
// (runtime/spec/format.md, section "In Front order"). The file stores each such mesh's
// triangles in the order Vecto stacks them with the bones' In Front at rest. While a pose
// gives a bone of the binding another In Front (an in_front track), the triangles are
// stacked again with Vecto's code (runtime/solver, puppet_order.hpp) from the solve mesh's
// per-vertex depth; the work runs only when a value changes, and allocates nothing once
// every value an action reaches has been seen.

#include <cstdint>
#include <memory>

namespace vecto_runtime {

class Character;
struct MeshOrderState;

class MeshOrder {
public:
  MeshOrder() noexcept;
  ~MeshOrder();
  // A copy starts from the file's order and stacks again on its next change.
  MeshOrder(const MeshOrder& other);
  MeshOrder& operator=(const MeshOrder& other);
  MeshOrder(MeshOrder&& other) noexcept;
  MeshOrder& operator=(MeshOrder&& other) noexcept;

  // Sizes everything for `character` (allocates; nothing without Live Mesh).
  void reset(const Character& character);
  // Start of a pose: every bone has its In Front at rest.
  void begin_pose() noexcept;
  // A pose's value of bone `node`'s in_front channel.
  void set_in_front(std::uint32_t node, double value) noexcept;
  // Bone `node`'s In Front in this pose: the value set this pose, else its rest value (the
  // SOLV bone record's for a bone of a Live Mesh binding, else its NODE record's). The
  // mixer blends from it (runtime/spec/format.md section 12.2).
  double in_front(std::uint32_t node) const noexcept;
  // The draw order of mesh `mesh` (MESH table 0) in this pose: triangle indices relative
  // to the mesh, or null to draw the triangles as stored.
  const std::uint32_t* order(std::uint32_t mesh) noexcept;
  // How many times a mesh attachment was stacked again (the re-stacking rule's work).
  std::uint32_t stackings() const noexcept;

private:
  const Character* character_ = nullptr;
  std::unique_ptr<MeshOrderState> state_;
};

}  // namespace vecto_runtime
