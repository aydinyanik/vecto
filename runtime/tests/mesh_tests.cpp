// GAME-010: mesh attachments and their weights. Round trip of the JSON and binary
// forms, validation of the MESH and WGHT rules, skinned vertex positions against
// hand-computed values, and no allocation when posing after warm-up. Global operator
// new is replaced by a counting allocator for this executable only.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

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
using tools::CharacterData;

LoadError load_error(const std::vector<std::uint8_t>& bytes) {
  Character character;
  return Character::load(bytes, character).error;
}

void round_trip(const std::string& sample_text, std::vector<std::uint8_t>& binary) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));
  if (!error.empty()) {
    std::fprintf(stderr, "read_json: %s\n", error.c_str());
  }
  binary = tools::encode_binary(data);
  Character character;
  const LoadStatus status = Character::load(binary, character);
  VR_CHECK(status.ok());
  if (!status.ok()) {
    std::fprintf(stderr, "load: %s\n", status.message.c_str());
    binary.clear();
    return;
  }
  const std::string text = tools::write_json(tools::decode_character(character));
  VR_CHECK(text == sample_text);
  CharacterData again;
  VR_CHECK(tools::read_json(text, again, error));
  VR_CHECK(tools::encode_binary(again) == binary);

  VR_CHECK(character.required_features() == (feature::mesh_attachments | feature::weights));
  VR_CHECK(character.mesh_count() == 1);
  VR_CHECK(character.mesh_vertex_count() == 6);
  VR_CHECK(character.mesh_triangle_count() == 4);
  VR_CHECK(character.skin_count() == 1);
  VR_CHECK(character.mesh_skin(0) == 0);
  VR_CHECK(character.skin_bone_count() == 2);
  VR_CHECK(character.vertex_weight_count() == 6);
}

// The only draw is the mesh, so its vertices start the output.
const Vertex& mesh_vertex(const Pose& pose, std::uint32_t index) {
  return pose.vertices()[index];
}

void skinning(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;

  // Setup pose: every vertex at its rest position, UVs on the 128 x 32 page.
  instance.pose(pose);
  VR_CHECK(pose.draws().size() == 1);
  VR_CHECK(pose.draws()[0].index_count == 12);
  VR_CHECK(pose.vertices().size() == 6);
  VR_CHECK_NEAR(mesh_vertex(pose, 2).x, 100, 1e-5);
  VR_CHECK_NEAR(mesh_vertex(pose, 2).y, -10, 1e-5);
  VR_CHECK_NEAR(mesh_vertex(pose, 2).u, 100.0 / 128.0, 1e-7);
  VR_CHECK_NEAR(mesh_vertex(pose, 5).v, 20.0 / 32.0, 1e-7);
  VR_CHECK(pose.indices()[3] == 0 && pose.indices()[4] == 4 && pose.indices()[5] == 1);

  // "bend" at frame 10: lower turns 90 degrees about its joint (50, 0).
  VR_CHECK(instance.set_action("bend"));
  instance.set_frame(10);
  instance.pose(pose);
  // Lower alone: bind (100, -10) -> (50, -10), turned to (10, 50), moved to (60, 50).
  VR_CHECK_NEAR(mesh_vertex(pose, 2).x, 60, 1e-5);
  VR_CHECK_NEAR(mesh_vertex(pose, 2).y, 50, 1e-5);
  // Half and half: upper keeps (50, 10); lower gives (40, 0); the blend is (45, 5).
  VR_CHECK_NEAR(mesh_vertex(pose, 4).x, 45, 1e-5);
  VR_CHECK_NEAR(mesh_vertex(pose, 4).y, 5, 1e-5);
  // Upper alone stays.
  VR_CHECK_NEAR(mesh_vertex(pose, 3).x, 0, 1e-5);
  VR_CHECK_NEAR(mesh_vertex(pose, 3).y, 10, 1e-5);
}

void partial_weights(const std::string& sample_text) {
  // A total below 1 holds the rest of the vertex with the binding space.
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));
  data.vertex_weights[2].weight[0] = 0.25f;  // vertex 2: lower 0.25, binding space 0.75
  const auto binary = tools::encode_binary(data);
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("bend"));
  instance.set_frame(10);
  instance.pose(pose);
  VR_CHECK_NEAR(pose.vertices()[2].x, 0.25 * 60 + 0.75 * 100, 1e-5);
  VR_CHECK_NEAR(pose.vertices()[2].y, 0.25 * 50 + 0.75 * -10, 1e-5);
}

void invalid_meshes(const std::string& sample_text) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));

  CharacterData heavy = data;
  heavy.vertex_weights[1].weight[0] = 0.75f;  // 0.75 + 0.5 > 1
  VR_CHECK(load_error(tools::encode_binary(heavy)) == LoadError::invalid_data);

  CharacterData outside = data;
  outside.mesh_triangles[0].c = 6;  // the mesh has 6 vertices
  VR_CHECK(load_error(tools::encode_binary(outside)) == LoadError::invalid_data);

  CharacterData unused = data;
  unused.vertex_weights[0].weight[1] = 0.1f;  // influence 1 is unused
  VR_CHECK(load_error(tools::encode_binary(unused)) == LoadError::invalid_data);

  CharacterData gap = data;
  gap.vertex_weights[1].bones = 0xFFFF01FFu;  // used influence after an unused one
  gap.vertex_weights[1].weight[0] = 0.0f;
  gap.vertex_weights[1].weight[1] = 0.5f;
  VR_CHECK(load_error(tools::encode_binary(gap)) == LoadError::invalid_data);

  CharacterData bone = data;
  bone.skin_bones[1].node = 7;
  VR_CHECK(load_error(tools::encode_binary(bone)) == LoadError::invalid_data);

  CharacterData texel = data;
  texel.mesh_vertices[2].u = 101;  // the region is 100 wide
  VR_CHECK(load_error(tools::encode_binary(texel)) == LoadError::invalid_data);

  CharacterData orphan = data;
  orphan.meshes.push_back(orphan.meshes[0]);  // a mesh record no attachment uses
  VR_CHECK(load_error(tools::encode_binary(orphan)) == LoadError::invalid_data);

  // The JSON form rejects a weight row naming an unlisted bone.
  std::string unknown_bone = sample_text;
  unknown_bone.replace(unknown_bone.find("[1, 1]"), 6, "[2, 1]");
  CharacterData rejected;
  VR_CHECK(!tools::read_json(unknown_bone, rejected, error));
  VR_CHECK(error.find("weights") != std::string::npos);
}

void no_allocation(const std::vector<std::uint8_t>& binary) {
  Character character;
  VR_CHECK(Character::load(binary, character).ok());
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("bend"));
  instance.pose(pose);  // warm-up: the pose buffers reach their size
  const std::size_t before = allocations;
  double checksum = 0;
  for (int step = 0; step < 1000; ++step) {
    instance.set_frame(static_cast<double>(step % 11));
    instance.pose(pose);
    checksum += static_cast<double>(pose.vertices()[2].y);
  }
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "pose allocated %zu times after warm-up\n", during);
  }
  VR_CHECK(checksum != 0);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_mesh_tests <samples directory>\n");
    return 2;
  }
  const std::string sample = vecto_runtime::test::read_text(std::string(argv[1]) + "/mesh_minimal.vchar.json");
  VR_CHECK(!sample.empty());
  std::vector<std::uint8_t> binary;
  round_trip(sample, binary);
  if (!binary.empty()) {
    skinning(binary);
    no_allocation(binary);
  }
  partial_weights(sample);
  invalid_meshes(sample);
  return vecto_runtime::test::finish("mesh");
}
