// GAME-012: In Front order inside the mesh attachments a Live Mesh moves
// (runtime/spec/format.md, section "In Front order"; mesh_order.hpp). Per solve mesh, the
// In Front its pins take this pose (each pin's bone: its in_front track value, or its rest
// value from SOLV) is compared with the values last stacked. Only when one differs is the
// per-vertex depth rebuilt, as Vecto's Puppet plan builds it (puppet_part_depth,
// puppet_part_order), and every mesh attachment of that solve mesh stacked again: each
// render vertex takes the depth at its rest point (puppet_value_at) and the triangles are
// sorted from the stored order (puppet_stack_sort, one texture), exactly as Vecto stacks a
// warped image. Back at the rest values, the stored order is Vecto's rest order already.

#include "vecto_runtime/mesh_order.hpp"

#include "vecto_runtime/character.hpp"

#include "live_mesh_shared.hpp"

#include "vecto/core/puppet_order.hpp"

#include <algorithm>
#include <vector>

namespace vecto_runtime {

namespace solver = vecto::core;

// Per solve mesh: the In Front of each pin and the per-vertex order they give.
struct SolveDepth {
  std::vector<double> rest;     // per pin: its bone's In Front at rest (SOLV)
  std::vector<double> values;   // per pin: the values last stacked
  std::vector<double> current;  // per pin: this pose's values
  bool at_rest = true;
  std::uint32_t revision = 0;  // counts the stackings
  bool reach_ready = false;
  bool spread_ready = false;
  solver::PuppetReach reach;   // from each pin's rest point, built on first need
  solver::PuppetReach spread;  // from the mesh's core, built on first need
  std::vector<solver::Point> rests;
  std::vector<float> depth;  // per solve vertex; empty while every pin has one value
  std::vector<float> order;  // per solve vertex: depth plus the spread tie-break
};

// Per mesh attachment a solve mesh moves (SOLV table 7).
struct AttachmentOrder {
  std::uint32_t revision = 0;
  bool stacked = false;
  std::vector<std::uint32_t> order;  // triangle indices, lowest depth first
  std::vector<float> at;             // per render vertex: its depth
  std::vector<solver::PuppetStackTriangle> triangles;
  std::vector<solver::PuppetStackTriangle> scratch;
};

struct MeshOrderState {
  std::vector<double> node_value;  // per node: this pose's in_front track value
  std::vector<std::uint8_t> keyed;  // per node: whether a track set it this pose
  std::vector<double> node_rest;    // per node: its rest In Front (SOLV for Live Mesh bones)
  std::vector<SolveDepth> solves;
  std::vector<AttachmentOrder> attachments;
  std::uint32_t stackings = 0;
};

namespace {

// Rebuilds `depth`'s per-vertex order when this pose's values differ from the last ones.
void update(const Character& character, LiveMeshShared& shared, std::uint32_t solve, const MeshOrderState& state,
            SolveDepth& depth) {
  const SolveMeshRecord mesh = character.solve_mesh(solve);
  const SolveBindingRecord binding = character.solve_binding(shared.binding_of[solve]);
  for (std::uint32_t pin = 0; pin < mesh.pin_count; ++pin) {
    const SolvePinRecord record = character.solve_pin(mesh.first_pin + pin);
    const SolveBoneRecord bone = character.solve_bone(binding.first_bone + record.bone);
    depth.current[pin] = state.keyed[bone.node] != 0 ? state.node_value[bone.node] : bone.in_front;
  }
  if (depth.current == depth.values) {
    return;
  }
  std::copy(depth.current.begin(), depth.current.end(), depth.values.begin());
  ++depth.revision;
  depth.at_rest = depth.values == depth.rest;
  if (depth.at_rest) {
    return;
  }
  const LiveMeshShared::Mesh& entry = shared.prepared(character, solve);
  const solver::PuppetMesh& solved = *entry.mesh;
  if (!depth.spread_ready) {
    depth.spread = solver::puppet_spread(solved);
    depth.spread_ready = true;
  }
  // As Vecto's Puppet plan: the first holding pin's value where they all agree.
  const double base = depth.values.empty() ? 0.0 : depth.values.front();
  if (solver::puppet_depth_varies(depth.values)) {
    if (!depth.reach_ready) {
      depth.rests.clear();
      for (const auto& recipe : entry.pins) {
        depth.rests.push_back(recipe.rest);
      }
      depth.reach = solver::puppet_reach(solved, depth.rests);
      depth.reach_ready = true;
    }
    solver::puppet_part_depth(solved, depth.values, depth.reach, base, depth.depth);
  } else {
    depth.depth.clear();
  }
  solver::puppet_part_order(solved, depth.depth, base, depth.spread, depth.order);
}

// Stacks one mesh attachment of a solve mesh by the solve mesh's current order.
void stack(const Character& character, const LiveMeshShared& shared, const SolvedMeshRecord& record,
           const SolveDepth& depth, AttachmentOrder& out, std::uint32_t& stackings) {
  out.stacked = false;
  if (depth.at_rest) {
    return;  // the stored order is Vecto's order at rest
  }
  ++stackings;
  const solver::PuppetMesh& solved = *shared.meshes[record.solve].mesh;
  const MeshRecord mesh = character.mesh(record.mesh);
  out.at.resize(mesh.vertex_count);
  for (std::uint32_t vertex = 0; vertex < mesh.vertex_count; ++vertex) {
    const SolvePointRecord rest = character.solve_point(record.first_point + vertex);
    out.at[vertex] = static_cast<float>(solver::puppet_value_at(solved, depth.order, {rest.x, rest.y}));
  }
  out.triangles.clear();
  solver::PuppetStackRange range;
  for (std::uint32_t triangle = 0; triangle < mesh.triangle_count; ++triangle) {
    const MeshTriangleRecord corners = character.mesh_triangle(mesh.first_triangle + triangle);
    out.triangles.push_back(
        solver::puppet_stack_triangle(out.at[corners.a], out.at[corners.b], out.at[corners.c], 0, triangle, range));
  }
  if (!solver::puppet_stack_varies(range)) {
    return;
  }
  solver::puppet_stack_sort(out.triangles, range, true, out.scratch);
  out.order.resize(out.triangles.size());
  for (std::size_t k = 0; k < out.triangles.size(); ++k) {
    out.order[k] = out.triangles[k].index;
  }
  out.stacked = true;
}

}  // namespace

MeshOrder::MeshOrder() noexcept = default;

MeshOrder::~MeshOrder() = default;

MeshOrder::MeshOrder(const MeshOrder& other) {
  if (other.character_ != nullptr) {
    reset(*other.character_);
  }
}

MeshOrder& MeshOrder::operator=(const MeshOrder& other) {
  if (this != &other) {
    character_ = nullptr;
    state_.reset();
    if (other.character_ != nullptr) {
      reset(*other.character_);
    }
  }
  return *this;
}

MeshOrder::MeshOrder(MeshOrder&& other) noexcept = default;

MeshOrder& MeshOrder::operator=(MeshOrder&& other) noexcept = default;

void MeshOrder::reset(const Character& character) {
  character_ = &character;
  state_.reset();
  const LiveMeshShared* shared = character.live_mesh_shared();
  if (shared == nullptr || character.solved_mesh_count() == 0) {
    return;
  }
  state_ = std::make_unique<MeshOrderState>();
  state_->node_value.assign(character.node_count(), 0.0);
  state_->keyed.assign(character.node_count(), 0);
  state_->node_rest.resize(character.node_count());
  for (std::uint32_t node = 0; node < character.node_count(); ++node) {
    state_->node_rest[node] = character.node(node).in_front;
  }
  for (std::uint32_t bone = 0; bone < character.solve_bone_count(); ++bone) {
    const SolveBoneRecord record = character.solve_bone(bone);
    if (record.node < character.node_count()) {
      state_->node_rest[record.node] = record.in_front;
    }
  }
  state_->solves.resize(character.solve_mesh_count());
  for (std::uint32_t solve = 0; solve < character.solve_mesh_count(); ++solve) {
    const SolveMeshRecord mesh = character.solve_mesh(solve);
    const SolveBindingRecord binding = character.solve_binding(shared->binding_of[solve]);
    SolveDepth& depth = state_->solves[solve];
    for (std::uint32_t pin = 0; pin < mesh.pin_count; ++pin) {
      const SolvePinRecord record = character.solve_pin(mesh.first_pin + pin);
      depth.rest.push_back(character.solve_bone(binding.first_bone + record.bone).in_front);
    }
    depth.values = depth.rest;
    depth.current = depth.rest;
  }
  state_->attachments.resize(character.solved_mesh_count());
  for (std::uint32_t solved = 0; solved < character.solved_mesh_count(); ++solved) {
    const MeshRecord mesh = character.mesh(character.solved_mesh(solved).mesh);
    AttachmentOrder& out = state_->attachments[solved];
    out.triangles.reserve(mesh.triangle_count);
    out.scratch.reserve(mesh.triangle_count);
    out.order.reserve(mesh.triangle_count);
    out.at.reserve(mesh.vertex_count);
  }
}

void MeshOrder::begin_pose() noexcept {
  if (state_) {
    std::fill(state_->keyed.begin(), state_->keyed.end(), std::uint8_t{0});
  }
}

void MeshOrder::set_in_front(std::uint32_t node, double value) noexcept {
  if (state_ && node < state_->keyed.size()) {
    state_->node_value[node] = value;
    state_->keyed[node] = 1;
  }
}

double MeshOrder::in_front(std::uint32_t node) const noexcept {
  if (!state_ || node >= state_->keyed.size()) {
    return character_ != nullptr && node < character_->node_count() ? character_->node(node).in_front : 0.0;
  }
  return state_->keyed[node] != 0 ? state_->node_value[node] : state_->node_rest[node];
}

const std::uint32_t* MeshOrder::order(std::uint32_t mesh) noexcept {
  if (!state_) {
    return nullptr;
  }
  const std::uint32_t solved = character_->mesh_solved(mesh);
  if (solved == kNone) {
    return nullptr;
  }
  LiveMeshShared& shared = *character_->live_mesh_shared();
  const SolvedMeshRecord record = character_->solved_mesh(solved);
  SolveDepth& depth = state_->solves[record.solve];
  update(*character_, shared, record.solve, *state_, depth);
  AttachmentOrder& out = state_->attachments[solved];
  if (out.revision != depth.revision) {
    out.revision = depth.revision;
    stack(*character_, shared, record, depth, out, state_->stackings);
  }
  return out.stacked ? out.order.data() : nullptr;
}

std::uint32_t MeshOrder::stackings() const noexcept {
  return state_ ? state_->stackings : 0;
}

}  // namespace vecto_runtime
