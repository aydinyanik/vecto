// GAME-011: Live Mesh (runtime/spec/format.md, sections "SOLV" and "Live Mesh"). Each
// solve mesh is rebuilt from the file as the solver's PuppetMesh and factored once per
// Character, on first use. Per pose, in the pose order after the world transforms, the
// first solved mesh a pose emits solves its binding: every bone's rest-to-posed map in the
// binding space poses its pins (pin_from), pose_puppet_part solves the mesh and holds the
// placing pins, and every render vertex is its rest point mapped by the solved mesh
// (puppet_map_point), eased by the binding's Influence, in character space. This is the
// sequence Vecto's Mesh binding runs (src/modifiers/rig_mesh_binding.cpp, puppet_plan.cpp)
// with the same solver code, so the same inputs give the same bits.

#include "vecto_runtime/live_mesh.hpp"

#include "vecto_runtime/instance.hpp"

#include "live_mesh_shared.hpp"

#include "vecto/core/puppet_solver.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace vecto_runtime {

namespace solver = vecto::core;

namespace {

// Vecto's pin defaults (PuppetPin::amount, PuppetPin::extent). Position and advanced pins,
// the only kinds the pin recipe holds, do not read them; they are set for identical pins.
constexpr double kPinAmount = 0.5;
constexpr double kPinExtent = 24;

solver::AffineTransform affine(const LiveMeshMap& map) noexcept {
  return {map.a, map.b, map.c, map.d, map.tx, map.ty};
}

// The pins of a recipe under `maps` (one per bone of the binding), as Vecto poses them.
void pose_pins(const Character& character, const SolveBindingRecord& binding,
               const std::vector<solver::PuppetPinRecipe>& recipe, std::span<const LiveMeshMap> maps,
               std::vector<solver::PuppetMeshPin>& pins) noexcept {
  pins.clear();
  for (const auto& entry : recipe) {
    const SolveBoneRecord bone = character.solve_bone(binding.first_bone + entry.bone);
    const LiveMeshMap map = entry.bone < maps.size() ? maps[entry.bone] : LiveMeshMap{};
    solver::PuppetMeshPin pin = solver::pin_from(entry, affine(map), bone.in_front);
    pin.amount = kPinAmount;
    pin.extent = kPinExtent;
    pins.push_back(pin);
  }
}

}  // namespace

// --- Shared by every Instance of a Character ------------------------------------------

std::shared_ptr<LiveMeshShared> make_live_mesh_shared(const Character& character) {
  if (character.solve_binding_count() == 0) {
    return {};
  }
  auto shared = std::make_shared<LiveMeshShared>();
  shared->count = character.solve_mesh_count();
  shared->meshes = std::make_unique<LiveMeshShared::Mesh[]>(shared->count);
  shared->binding_of.assign(shared->count, 0);
  for (std::uint32_t index = 0; index < character.solve_binding_count(); ++index) {
    const SolveBindingRecord binding = character.solve_binding(index);
    shared->largest_bones = std::max(shared->largest_bones, binding.bone_count);
    for (std::uint32_t mesh = binding.first_mesh; mesh < binding.first_mesh + binding.mesh_count; ++mesh) {
      shared->binding_of[mesh] = index;
      shared->largest_pins = std::max(shared->largest_pins, character.solve_mesh(mesh).pin_count);
    }
  }
  shared->point_maps = std::make_unique<solver::PuppetMapCache[]>(character.solved_mesh_count());  // GAME-061
  for (std::uint32_t mesh = 0; mesh < shared->count; ++mesh) {  // GAME-061
    shared->influence_of.push_back(character.solve_binding(shared->binding_of[mesh]).influence);
  }
  return shared;
}

const LiveMeshShared::Mesh& LiveMeshShared::prepared(const Character& character, std::uint32_t index) {
  Mesh& entry = meshes[index];
  std::call_once(entry.once, [&] {
    const SolveMeshRecord record = character.solve_mesh(index);
    const SolveBindingRecord binding = character.solve_binding(binding_of[index]);
    auto mesh = std::make_shared<solver::PuppetMesh>();
    mesh->rest.reserve(record.vertex_count);
    mesh->vertex_component.reserve(record.vertex_count);
    for (std::uint32_t vertex = 0; vertex < record.vertex_count; ++vertex) {
      const SolveVertexRecord at = character.solve_vertex(record.first_vertex + vertex);
      mesh->rest.push_back({at.x, at.y});
      mesh->vertex_component.push_back(at.component);
    }
    std::vector<float> stiffness;
    stiffness.reserve(record.triangle_count);
    bool stiff = false;
    mesh->triangles.reserve(record.triangle_count);
    for (std::uint32_t triangle = 0; triangle < record.triangle_count; ++triangle) {
      const SolveTriangleRecord at = character.solve_triangle(record.first_triangle + triangle);
      mesh->triangles.push_back({at.a, at.b, at.c});
      stiffness.push_back(at.stiffness);
      stiff = stiff || at.stiffness != 0.0F;
    }
    // Vecto factors without Field stiffness when every triangle samples 0.
    if (!stiff) {
      stiffness.clear();
    }
    mesh->boundary.reserve(record.edge_count);
    for (std::uint32_t edge = 0; edge < record.edge_count; ++edge) {
      const SolveEdgeRecord at = character.solve_edge(record.first_edge + edge);
      mesh->boundary.push_back({at.a, at.b});
    }
    mesh->components = record.components;
    mesh->spacing = record.spacing;
    mesh->index();

    entry.pins.reserve(record.pin_count);
    for (std::uint32_t pin = 0; pin < record.pin_count; ++pin) {
      const SolvePinRecord at = character.solve_pin(record.first_pin + pin);
      solver::PuppetPinRecipe recipe;
      recipe.part = index;
      recipe.bone = at.bone;
      recipe.type = static_cast<solver::PuppetPinType>(at.type);
      recipe.rest = {at.rest_x, at.rest_y};
      recipe.where.triangle = at.triangle;
      recipe.where.weights = {at.weight[0], at.weight[1], at.weight[2]};
      entry.pins.push_back(recipe);
    }
    // The system depends on the pins' types and rest points, not on where they go.
    std::vector<solver::PuppetMeshPin> rest_pins;
    pose_pins(character, binding, entry.pins, {}, rest_pins);
    entry.system = solver::build_puppet_system(mesh, rest_pins, static_cast<solver::PuppetEngine>(binding.engine),
                                               stiffness);
    // GAME-061: locate the render points of every solved-mesh record of this solve mesh once.
    std::vector<solver::Point> pin_rests;
    for (const auto& recipe : entry.pins) {
      if (solver::puppet_pin_places(recipe.type)) {
        pin_rests.push_back(recipe.rest);
      }
    }
    for (std::uint32_t solved = 0; solved < character.solved_mesh_count(); ++solved) {
      const SolvedMeshRecord solved_record = character.solved_mesh(solved);
      if (solved_record.solve != index) {
        continue;
      }
      std::vector<solver::Point> points(character.mesh(solved_record.mesh).vertex_count);
      for (std::uint32_t point = 0; point < points.size(); ++point) {
        const SolvePointRecord rest = character.solve_point(solved_record.first_point + point);
        points[point] = {rest.x, rest.y};
      }
      point_maps[solved].build(*mesh, points, pin_rests);
    }
    entry.mesh = std::move(mesh);
  });
  return entry;
}

void Character::prepare_solve() const {
  if (!live_mesh_) {
    return;
  }
  for (std::uint32_t index = 0; index < live_mesh_->count; ++index) {
    live_mesh_->prepared(*this, index);
  }
}

// --- One caller's scratch -------------------------------------------------------------

struct LiveMeshState {
  solver::PuppetWorkspace workspace;
  std::vector<solver::PuppetPose> poses;  // per solve mesh
  std::vector<solver::PuppetMeshPin> pins;
  // GAME-061: per solved-mesh record, whether its last solve holds the pins its point map assumed.
  std::vector<std::uint8_t> matched;
};

LiveMeshSolver::LiveMeshSolver() noexcept = default;

LiveMeshSolver::LiveMeshSolver(const Character& character) {
  reset(character);
}

LiveMeshSolver::~LiveMeshSolver() = default;

LiveMeshSolver::LiveMeshSolver(const LiveMeshSolver& other) {
  if (other.character_ != nullptr) {
    reset(*other.character_);
  }
}

LiveMeshSolver& LiveMeshSolver::operator=(const LiveMeshSolver& other) {
  if (this != &other) {
    character_ = nullptr;
    state_.reset();
    if (other.character_ != nullptr) {
      reset(*other.character_);
    }
  }
  return *this;
}

LiveMeshSolver::LiveMeshSolver(LiveMeshSolver&& other) noexcept = default;

LiveMeshSolver& LiveMeshSolver::operator=(LiveMeshSolver&& other) noexcept = default;

void LiveMeshSolver::reset(const Character& character) {
  character_ = &character;
  state_.reset();
  const LiveMeshShared* shared = character.live_mesh_shared();
  if (shared == nullptr) {
    return;
  }
  state_ = std::make_unique<LiveMeshState>();
  state_->poses.resize(shared->count);
  state_->pins.reserve(shared->largest_pins);
  state_->matched.assign(character.solved_mesh_count(), 0);  // GAME-061
}

void LiveMeshSolver::solve(std::uint32_t binding, std::span<const LiveMeshMap> maps) noexcept {
  if (character_ == nullptr || !state_ || binding >= character_->solve_binding_count()) {
    return;
  }
  LiveMeshShared& shared = *character_->live_mesh_shared();
  const SolveBindingRecord record = character_->solve_binding(binding);
  const auto engine = static_cast<solver::PuppetEngine>(record.engine);
  for (std::uint32_t index = record.first_mesh; index < record.first_mesh + record.mesh_count; ++index) {
    const LiveMeshShared::Mesh& mesh = shared.prepared(*character_, index);
    pose_pins(*character_, record, mesh.pins, maps, state_->pins);
    solver::pose_puppet_part(*mesh.mesh, mesh.system.get(), state_->pins, engine, record.refinement,
                             state_->workspace, state_->poses[index]);
    // GAME-061: whether the located render points of this solve mesh's records apply to this solve.
    for (std::uint32_t solved = 0; solved < state_->matched.size(); ++solved) {
      if (character_->solved_mesh(solved).solve == index) {
        state_->matched[solved] = shared.point_maps[solved].matches(state_->poses[index]) ? 1 : 0;
      }
    }
  }
}

void LiveMeshSolver::solved_vertex(std::uint32_t mesh, std::uint32_t vertex, double& x, double& y) const noexcept {
  const SolveMeshRecord record = character_->solve_mesh(mesh);
  const SolveVertexRecord rest = character_->solve_vertex(record.first_vertex + vertex);
  x = rest.x;
  y = rest.y;
  if (state_ && vertex < state_->poses[mesh].positions.size()) {
    x = state_->poses[mesh].positions[vertex].x;
    y = state_->poses[mesh].positions[vertex].y;
  }
}

void LiveMeshSolver::mapped_point(std::uint32_t solved, std::uint32_t point, double& x, double& y) const noexcept {
  const SolvedMeshRecord record = character_->solved_mesh(solved);
  const SolvePointRecord rest = character_->solve_point(record.first_point + point);
  x = rest.x;
  y = rest.y;
  const LiveMeshShared* shared = character_->live_mesh_shared();
  if (!state_ || shared == nullptr) {
    return;
  }
  const LiveMeshShared::Mesh& entry = shared->meshes[record.solve];
  const solver::PuppetPose& pose = state_->poses[record.solve];
  if (!entry.mesh || pose.positions.size() != entry.mesh->rest.size()) {
    return;  // not solved yet: the rest point
  }
  // GAME-061: the render point located once (the same bits as puppet_map_point).
  const solver::PuppetMapCache& located = shared->point_maps[solved];
  const solver::Point mapped = point < located.size()
                                   ? located.map(*entry.mesh, pose, point, state_->matched[solved] != 0)
                                   : solver::puppet_map_point(*entry.mesh, pose, {rest.x, rest.y});
  // As Vecto's Mesh binding (map_rig_binding): the binding's Influence eases toward rest.
  const double influence = shared->influence_of[record.solve];  // GAME-061: read once at load
  x = rest.x + (mapped.x - rest.x) * influence;
  y = rest.y + (mapped.y - rest.y) * influence;
}

// --- Instance: the pose order's mesh solve ----------------------------------------------

namespace {

// a · b: b applies first.
template <class Matrix>
Matrix multiply(const Matrix& a, const Matrix& b) noexcept {
  return Matrix{a.a * b.a + a.c * b.b,         a.b * b.a + a.d * b.b,         a.a * b.c + a.c * b.d,
                a.b * b.c + a.d * b.d,         a.a * b.tx + a.c * b.ty + a.tx, a.b * b.tx + a.d * b.ty + a.ty};
}

}  // namespace

void Instance::init_live_mesh() {
  const LiveMeshShared* shared = character_->live_mesh_shared();
  if (shared == nullptr) {
    return;
  }
  live_mesh_.reset(*character_);
  live_maps_.resize(shared->largest_bones);
  live_solved_.assign(character_->solve_binding_count(), 0);
  live_space_.resize(character_->solve_binding_count());
}

void Instance::begin_live_mesh_pose() noexcept {
  std::fill(live_solved_.begin(), live_solved_.end(), std::uint8_t{0});
}

std::uint32_t Instance::live_mesh_prepare(std::uint32_t mesh) noexcept {
  if (live_solved_.empty()) {
    return kNone;
  }
  if (skinning_only(mesh)) {
    return kNone;  // GAME-052: skinning-only mode skins by the weights alone
  }
  const std::uint32_t solved = character_->mesh_solved(mesh);
  if (solved == kNone) {
    return kNone;
  }
  const std::uint32_t binding = character_->live_mesh_shared()->binding_of[character_->solved_mesh(solved).solve];
  if (live_solved_[binding] != 0) {
    return solved;
  }
  live_solved_[binding] = 1;
  ++work_.mesh_solves;  // GAME-061
  const SolveBindingRecord record = character_->solve_binding(binding);
  // The posed binding space: its node's carried frame times the stored offset.
  const Matrix offset{record.space_a, record.space_b, record.space_c, record.space_d, record.space_tx, record.space_ty};
  const Matrix space = multiply(carried_[record.node], offset);
  live_space_[binding] = space;
  const double determinant = space.a * space.d - space.b * space.c;
  const bool invertible = std::isfinite(determinant) && std::abs(determinant) > 0.0;
  Matrix inverse{1, 0, 0, 1, 0, 0};
  if (invertible) {
    inverse.a = space.d / determinant;
    inverse.b = -space.b / determinant;
    inverse.c = -space.c / determinant;
    inverse.d = space.a / determinant;
    inverse.tx = -(inverse.a * space.tx + inverse.c * space.ty);
    inverse.ty = -(inverse.b * space.tx + inverse.d * space.ty);
  }
  // Each bone's rest-to-posed map in the binding space: binding space at rest -> the bone's
  // carried frame at rest (bind) -> its carried frame now -> the binding space now.
  for (std::uint32_t k = 0; k < record.bone_count; ++k) {
    const SolveBoneRecord bone = character_->solve_bone(record.first_bone + k);
    const Matrix bind{bone.bind_a, bone.bind_b, bone.bind_c, bone.bind_d, bone.bind_tx, bone.bind_ty};
    Matrix map = invertible ? multiply(inverse, multiply(carried_[bone.node], bind)) : Matrix{1, 0, 0, 1, 0, 0};
    // A bone's Influence eases its hold back toward rest (as Vecto's prepare_rig_binding).
    if (const double influence = bone.influence; influence < 1) {
      map = Matrix{1 + (map.a - 1) * influence, map.b * influence, map.c * influence,
                   1 + (map.d - 1) * influence, map.tx * influence, map.ty * influence};
    }
    live_maps_[k] = LiveMeshMap{map.a, map.b, map.c, map.d, map.tx, map.ty};
  }
  live_mesh_.solve(binding, std::span<const LiveMeshMap>(live_maps_.data(), record.bone_count));
  return solved;
}

void Instance::live_mesh_vertex(std::uint32_t solved, std::uint32_t vertex, double& x, double& y) const noexcept {
  double bx = 0;
  double by = 0;
  live_mesh_.mapped_point(solved, vertex, bx, by);
  const std::uint32_t binding = character_->live_mesh_shared()->binding_of[character_->solved_mesh(solved).solve];
  const Matrix& space = live_space_[binding];
  x = space.a * bx + space.c * by + space.tx;
  y = space.b * bx + space.d * by + space.ty;
}

}  // namespace vecto_runtime
