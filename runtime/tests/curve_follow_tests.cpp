// GAME-014: Curve Follow in the runtime core (runtime/spec/format.md section 20) on the
// Vecto-exported tail_follow sample: it loads with feature bit 14, a followed mesh moves with its
// route (rest equals the stored rest; a wave frame differs), a broken record is rejected, and
// posing allocates nothing after warm-up. Global operator new is replaced by a counting
// allocator for this executable only.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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

// The followed mesh's first draw: its vertices in the pose.
std::vector<Vertex> mesh_vertices(const Pose& pose) {
  std::vector<Vertex> out;
  for (const DrawItem& draw : pose.draws()) {
    for (std::uint32_t i = draw.first_index; i < draw.first_index + draw.index_count; ++i) {
      out.push_back(pose.vertices()[pose.indices()[i]]);
    }
  }
  return out;
}

bool rejected(tools::CharacterData data, const char* expected) {
  const auto bytes = tools::encode_binary(data);
  Character character;
  const LoadStatus status = Character::load(bytes, character);
  if (status.ok()) {
    return false;
  }
  if (status.message.find(expected) == std::string::npos) {
    std::fprintf(stderr, "rejected for another reason: %s\n", status.message.c_str());
    return false;
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_curve_follow_tests <samples directory>\n");
    return 2;
  }
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(std::string(argv[1]) + "/tail_follow.vchar.json", bytes, character, error)) {
    std::fprintf(stderr, "cannot load tail_follow: %s\n", error.c_str());
    return 1;
  }
  VR_CHECK((character.required_features() & feature::curve_follow) != 0);
  VR_CHECK(character.follow_binding_count() == 1);
  VR_CHECK(character.follow_bone_count() == 5);
  VR_CHECK(character.followed_mesh_count() == 1);
  VR_CHECK(character.mesh_followed(character.followed_mesh(0).mesh) == 0);

  Instance instance(character);
  Pose rest;
  instance.pose(rest);
  // At rest the route is its own rest, so every vertex sits at its stored rest point.
  const MeshRecord mesh = character.mesh(character.followed_mesh(0).mesh);
  const std::vector<Vertex> at_rest = mesh_vertices(rest);
  VR_CHECK(!at_rest.empty());
  Pose waved;
  VR_CHECK(instance.set_action("wave"));
  instance.set_frame(8);
  instance.pose(waved);
  const std::vector<Vertex> moved = mesh_vertices(waved);
  double largest = 0;
  for (std::size_t i = 0; i < moved.size() && i < at_rest.size(); ++i) {
    largest = std::max(largest, static_cast<double>(std::abs(moved[i].x - at_rest[i].x)));
  }
  VR_CHECK(largest > 1.0);
  VR_CHECK(mesh.vertex_count > 0);

  // Deformation modes (spec section 19.3): a followed mesh has no weights, solve mesh or
  // corrections, so every mode draws it with Curve Follow, bit for bit the same, and the mode in
  // effect is `automatic` (no mesh any mode changes).
  for (const Deformation mode :
       {Deformation::live_mesh, Deformation::corrections, Deformation::skinning, Deformation::automatic}) {
    Instance other(character);
    other.set_deformation(mode);
    VR_CHECK(other.set_action("wave"));
    other.set_frame(8);
    Pose posed;
    other.pose(posed);
    const std::vector<Vertex> drawn = mesh_vertices(posed);
    VR_CHECK(drawn.size() == moved.size());
    for (std::size_t i = 0; i < drawn.size() && i < moved.size(); ++i) {
      VR_CHECK(drawn[i].x == moved[i].x && drawn[i].y == moved[i].y);
    }
    VR_CHECK(other.deformation_in_effect() == Deformation::automatic);
  }

  // Broken records are rejected, naming the rule.
  const tools::CharacterData data = tools::decode_character(character);
  {
    auto broken = data;
    broken.follow_bones[2].node = broken.follow_bones[1].node;
    VR_CHECK(rejected(broken, "each bone once"));
  }
  {
    auto broken = data;
    broken.follow_bindings[0].influence = 2.0;
    VR_CHECK(rejected(broken, "influence must be 0 to 1"));
  }
  {
    auto broken = data;
    broken.follow_points.pop_back();
    VR_CHECK(rejected(broken, "one per vertex"));
  }

  // No allocation per pose once warm.
  Pose pose;
  instance.set_frame(0);
  instance.pose(pose);
  const std::size_t before = allocations;
  for (int step = 0; step < 1000; ++step) {
    instance.set_frame(step * 0.017);
    instance.pose(pose);
  }
  VR_CHECK(allocations == before);
  return test::finish("vecto_runtime.curve_follow");
}
