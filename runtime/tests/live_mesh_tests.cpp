// GAME-011: Live Mesh (SOLV). Loads the Vecto-exported sample live_arm (two rectangles bound
// with the Mesh method to a two-Bone arm), checks the SOLV validation rules, that two
// instances and a copied instance pose the same bits from shared factors, and that posing
// allocates nothing after warm-up; prints the factor time and the per-frame time. Global
// operator new is replaced by a counting allocator for this executable only. The bitwise
// comparison with Vecto's solve runs in `vchar conform` on live_arm.reference.json.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace {

std::size_t allocations = 0;

void* counted_allocation(std::size_t size) {
  ++allocations;
  void* memory = std::malloc(size == 0 ? 1 : size);
  if (memory == nullptr) {
    std::abort();
  }
  return memory;
}

}  // namespace

void* operator new(std::size_t size) {
  return counted_allocation(size);
}

void* operator new[](std::size_t size) {
  return counted_allocation(size);
}

void operator delete(void* memory) noexcept {
  std::free(memory);
}

void operator delete[](void* memory) noexcept {
  std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
  std::free(memory);
}

void operator delete[](void* memory, std::size_t) noexcept {
  std::free(memory);
}

namespace {

using namespace vecto_runtime;
using tools::CharacterData;
using Clock = std::chrono::steady_clock;

constexpr const char* kAction = "poses";
constexpr int kFrames = 6;

LoadError load_error(const CharacterData& data) {
  const std::vector<std::uint8_t> bytes = tools::encode_binary(data);
  Character character;
  return Character::load(bytes, character).error;
}

bool same_vertices(const Pose& a, const Pose& b) {
  if (a.vertices().size() != b.vertices().size()) {
    return false;
  }
  return std::memcmp(a.vertices().data(), b.vertices().data(), a.vertices().size() * sizeof(Vertex)) == 0;
}

void validation(const CharacterData& data) {
  VR_CHECK(load_error(data) == LoadError::none);

  CharacterData bone = data;
  bone.solve_pins[0].bone = bone.solve_bindings[0].bone_count;  // names no bone of its binding
  VR_CHECK(load_error(bone) == LoadError::invalid_data);

  CharacterData stiffness = data;
  stiffness.solve_triangles[0].stiffness = 2.0f;
  VR_CHECK(load_error(stiffness) == LoadError::invalid_data);

  CharacterData refinement = data;
  refinement.solve_bindings[0].refinement = kMaximumRefinement + 1;
  VR_CHECK(load_error(refinement) == LoadError::invalid_data);

  CharacterData space = data;
  space.solve_bindings[0].space_a = 0;
  space.solve_bindings[0].space_b = 0;
  VR_CHECK(load_error(space) == LoadError::invalid_data);

  CharacterData points = data;
  points.solve_points.pop_back();  // a solved mesh needs one point per render vertex
  VR_CHECK(load_error(points) == LoadError::invalid_data);

  CharacterData type = data;
  type.solve_pins[0].type = 1;  // starch: not part of a pin recipe
  VR_CHECK(load_error(type) == LoadError::invalid_data);
}

void posing(const std::vector<std::uint8_t>& binary) {
  const auto loading = Clock::now();
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  const auto loaded = Clock::now();
  VR_CHECK(character.solve_binding_count() == 1 && character.solved_mesh_count() > 0);
  VR_CHECK((character.required_features() & feature::solve_mesh) != 0);
  // Factoring is lazy: loading does not factor; prepare_solve (or the first pose) does.
  character.prepare_solve();
  const auto factored = Clock::now();

  Instance instance(character);
  Instance other(character);
  Pose pose;
  Pose other_pose;
  VR_CHECK(instance.set_action(kAction) && other.set_action(kAction));
  for (int frame = 0; frame <= kFrames; ++frame) {
    instance.set_frame(frame);
    instance.pose(pose);
    other.set_frame(frame);
    other.pose(other_pose);
    VR_CHECK(same_vertices(pose, other_pose));
  }
  // A copied instance has its own scratch and poses the same bits.
  Instance copy = instance;
  Pose copy_pose;
  copy.set_frame(5);
  copy.pose(copy_pose);
  instance.set_frame(5);
  instance.pose(pose);
  VR_CHECK(same_vertices(pose, copy_pose));

  // The rest pose leaves the render vertices where the mesh attachment puts them; a bent
  // frame moves them.
  instance.set_action_index(kNone);
  instance.pose(pose);
  Pose rest = pose;
  VR_CHECK(instance.set_action(kAction));
  instance.set_frame(6);
  instance.pose(pose);
  VR_CHECK(!same_vertices(pose, rest));

  // No allocation once warm.
  const std::size_t before = allocations;
  constexpr int kRepeats = 1000;
  double checksum = 0;
  const auto start = Clock::now();
  for (int step = 0; step < kRepeats; ++step) {
    instance.set_frame(static_cast<double>(1 + step % kFrames));
    instance.pose(pose);
    checksum += static_cast<double>(pose.vertices().back().x);
  }
  const auto done = Clock::now();
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "pose allocated %zu times after warm-up\n", during);
  }
  VR_CHECK(checksum != 0);

  // The solve alone (pins, back-substitution, hold), without the render vertices.
  LiveMeshSolver solver(character);
  std::vector<LiveMeshMap> maps(character.solve_binding(0).bone_count);
  maps.back() = LiveMeshMap{0.9, 0.43588989, -0.43588989, 0.9, 30, -60};
  solver.solve(0, maps);
  const auto solve_start = Clock::now();
  for (int step = 0; step < kRepeats; ++step) {
    maps.back().tx = 30 + (step % 7);
    solver.solve(0, maps);
  }
  const auto solve_done = Clock::now();

  std::size_t vertices = 0;
  std::size_t triangles = 0;
  for (std::uint32_t mesh = 0; mesh < character.solve_mesh_count(); ++mesh) {
    vertices += character.solve_mesh(mesh).vertex_count;
    triangles += character.solve_mesh(mesh).triangle_count;
  }
  const SolveBindingRecord binding = character.solve_binding(0);
  std::printf("live_arm: %u solve mesh(es), %zu solve vertices, %zu triangles, %u pins, %s, refinement %u, "
              "%zu output vertices\n",
              character.solve_mesh_count(), vertices, triangles, character.solve_pin_count(),
              binding.engine == 0 ? "rigid" : "flexible", binding.refinement, pose.vertices().size());
  std::printf("live_arm: load %.3f ms, factor %.3f ms, pose with solve %.1f us per frame (mean of %d)\n",
              std::chrono::duration<double, std::milli>(loaded - loading).count(),
              std::chrono::duration<double, std::milli>(factored - loaded).count(),
              std::chrono::duration<double, std::micro>(done - start).count() / kRepeats, kRepeats);
  std::printf("live_arm: solve alone %.1f us per frame (mean of %d)\n",
              std::chrono::duration<double, std::micro>(solve_done - solve_start).count() / kRepeats, kRepeats);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_live_mesh_tests <samples directory>\n");
    return 2;
  }
  const std::string sample = vecto_runtime::test::read_text(std::string(argv[1]) + "/live_arm.vchar.json");
  VR_CHECK(!sample.empty());
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample, data, error));
  if (!error.empty()) {
    std::fprintf(stderr, "read_json: %s\n", error.c_str());
  }
  if (data.solve_bindings.empty()) {
    std::fprintf(stderr, "the sample has no Live Mesh binding\n");
    return vecto_runtime::test::finish("live_mesh") + 1;
  }
  // The JSON form rejects an unknown engine.
  std::string engine = sample;
  const auto at = engine.find("\"engine\": \"rigid\"");
  VR_CHECK(at != std::string::npos);
  if (at != std::string::npos) {
    engine.replace(at, 17, "\"engine\": \"soft\"");
    CharacterData rejected;
    VR_CHECK(!tools::read_json(engine, rejected, error));
  }
  validation(data);
  posing(tools::encode_binary(data));
  return vecto_runtime::test::finish("live_mesh");
}
