// GAME-052: bone overrides game code sets (Instance::set_bone_override), skinning-only mode
// and the deformation in effect (runtime/spec/format.md section 19). Global operator new is
// replaced by a counting allocator for this executable, so posing with overrides can be
// checked to allocate nothing.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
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

struct Loaded {
  std::vector<std::uint8_t> bytes;
  Character character;
};

bool load(const std::string& directory, const char* name, Loaded& out) {
  std::string error;
  if (!tools::load_any(directory + "/" + name, out.bytes, out.character, error)) {
    std::fprintf(stderr, "%s: %s\n", name, error.c_str());
    return false;
  }
  return true;
}

bool same_world(const Pose& a, const Pose& b) {
  return a.world().size() == b.world().size() &&
         std::memcmp(a.world().data(), b.world().data(), a.world().size_bytes()) == 0;
}

bool same_vertices(const Pose& a, const Pose& b) {
  return a.vertices().size() == b.vertices().size() &&
         std::memcmp(a.vertices().data(), b.vertices().data(), a.vertices().size_bytes()) == 0;
}

double world_angle(const Affine& frame) {
  return std::atan2(static_cast<double>(frame.b), static_cast<double>(frame.a)) * 180.0 / 3.14159265358979323846;
}

double wrapped(double degrees) {
  double value = std::fmod(degrees, 360.0);
  if (value > 180.0) {
    value -= 360.0;
  }
  if (value <= -180.0) {
    value += 360.0;
  }
  return value;
}

void check_overrides(const Character& character) {
  const std::uint32_t root = character.find_node("root");
  const std::uint32_t body = character.find_node("body");
  const std::uint32_t arm = character.find_node("arm");
  VR_CHECK(root != kNone && body != kNone && arm != kNone);
  Instance instance(character);
  Pose baseline;
  instance.pose(baseline);
  Pose pose;

  // Weight 1 replaces the sampled value; the root has no parent, so its world is its local.
  VR_CHECK(instance.set_bone_override(root, BoneChannel::translate, 50.0, 60.0, 1.0));
  VR_CHECK(instance.bone_overridden(root));
  instance.pose(pose);
  VR_CHECK(pose.world()[root].tx == 50.0f && pose.world()[root].ty == 60.0f);
  // Weight 0.5 blends halfway from the setup value (100, 200).
  VR_CHECK(instance.set_bone_override(root, BoneChannel::translate, 50.0, 60.0, 0.5));
  instance.pose(pose);
  VR_CHECK(pose.world()[root].tx == 75.0f && pose.world()[root].ty == 130.0f);
  // A weight above 1 is clamped to 1.
  VR_CHECK(instance.set_bone_override(root, BoneChannel::translate, 50.0, 60.0, 2.0));
  instance.pose(pose);
  VR_CHECK(pose.world()[root].tx == 50.0f);
  // Weight 0 leaves the pose exactly as without an override.
  VR_CHECK(instance.set_bone_override(root, BoneChannel::translate, 50.0, 60.0, 0.0));
  instance.pose(pose);
  VR_CHECK(same_world(pose, baseline) && same_vertices(pose, baseline));

  // Rotation and scale of the root, then clearing returns the exact baseline.
  VR_CHECK(instance.set_bone_override(root, BoneChannel::rotate, 90.0, 0.0, 1.0));
  VR_CHECK(instance.set_bone_override(root, BoneChannel::scale, 2.0, 3.0, 1.0));
  instance.pose(pose);
  VR_CHECK(pose.world()[root].a == 0.0f && pose.world()[root].b == 2.0f);
  VR_CHECK(pose.world()[root].c == -3.0f && pose.world()[root].d == 0.0f);
  VR_CHECK(instance.clear_bone_override(root, BoneChannel::scale));
  VR_CHECK(!instance.clear_bone_override(root, BoneChannel::scale));
  VR_CHECK(instance.bone_overridden(root));
  VR_CHECK(instance.clear_bone_override(root));
  VR_CHECK(!instance.bone_overridden(root));
  instance.pose(pose);
  VR_CHECK(same_world(pose, baseline) && same_vertices(pose, baseline));

  // Refusals change nothing.
  VR_CHECK(!instance.set_bone_override(character.node_count(), BoneChannel::rotate, 1.0, 0.0, 1.0));
  VR_CHECK(!instance.set_bone_override(root, BoneChannel::rotate, std::numeric_limits<double>::quiet_NaN(), 0.0, 1.0));
  VR_CHECK(!instance.set_bone_override(root, BoneChannel::translate, 1.0, 1.0, std::numeric_limits<double>::infinity()));
  VR_CHECK(!instance.set_bone_override(root, static_cast<BoneChannel>(7), 1.0, 1.0, 1.0));
  VR_CHECK(!instance.bone_overridden(root));

  // Over a playing action: the arm's rotation relative to its parent Bone is the override.
  VR_CHECK(instance.set_action("walk"));
  instance.set_frame(12.0);
  VR_CHECK(instance.set_bone_override(arm, BoneChannel::rotate, 30.0, 0.0, 1.0));
  instance.pose(pose);
  VR_CHECK_NEAR(wrapped(world_angle(pose.world()[arm]) - world_angle(pose.world()[body])), 30.0, 1e-3);
  instance.clear_bone_overrides();
  VR_CHECK(!instance.bone_overridden(arm));
}

// An override blends with the value the pose sets give (spec section 19.1): face_pose's
// "open" pose (weight 0.3) moves the Jaw down; weight 1 replaces that, weight 0.5 is halfway.
void check_pose_sets(const std::string& directory) {
  Loaded face;
  if (!load(directory, "face_pose.vchar.json", face)) {
    VR_CHECK(false);
    return;
  }
  const Character& character = face.character;
  const std::uint32_t jaw = character.find_node("Jaw");
  const std::uint32_t head = character.find_node("Head");
  VR_CHECK(jaw != kNone && head != kNone && character.node(jaw).parent == head);
  Instance instance(character);
  VR_CHECK(instance.set_action("faces"));
  Pose posed;
  instance.pose(posed);
  const Affine parent = posed.world()[head];
  const auto place = [&parent](double x, double y, double& out_x, double& out_y) {
    out_x = parent.a * x + parent.c * y + parent.tx;
    out_y = parent.b * x + parent.d * y + parent.ty;
  };
  // The pose set moved the Jaw away from its setup place.
  const NodeRecord rest = character.node(jaw);
  double rest_x = 0;
  double rest_y = 0;
  place(rest.translate_x, rest.translate_y, rest_x, rest_y);
  VR_CHECK(std::fabs(static_cast<double>(posed.world()[jaw].ty) - rest_y) > 1.0);

  const double vx = 7.0;
  const double vy = -20.0;
  double want_x = 0;
  double want_y = 0;
  place(vx, vy, want_x, want_y);
  Pose overridden;
  VR_CHECK(instance.set_bone_override(jaw, BoneChannel::translate, vx, vy, 1.0));
  instance.pose(overridden);
  VR_CHECK_NEAR(overridden.world()[jaw].tx, want_x, 1e-4);
  VR_CHECK_NEAR(overridden.world()[jaw].ty, want_y, 1e-4);
  VR_CHECK(instance.set_bone_override(jaw, BoneChannel::translate, vx, vy, 0.5));
  instance.pose(overridden);
  VR_CHECK_NEAR(overridden.world()[jaw].tx, 0.5 * posed.world()[jaw].tx + 0.5 * want_x, 1e-4);
  VR_CHECK_NEAR(overridden.world()[jaw].ty, 0.5 * posed.world()[jaw].ty + 0.5 * want_y, 1e-4);
  // The pose set's scale on the Brow is not touched by an override of the Jaw.
  const std::uint32_t brow = character.find_node("Brow");
  VR_CHECK(std::memcmp(&overridden.world()[brow], &posed.world()[brow], sizeof(Affine)) == 0);
}

void check_deformation(const std::string& directory) {
  struct Case {
    const char* file;
    Deformation requested;
    Deformation effect;
  };
  const Case cases[] = {
      {"cutout_minimal.vchar.json", Deformation::automatic, Deformation::automatic},
      {"weighted_arm.vchar.json", Deformation::automatic, Deformation::skinning},
      {"weighted_arm.vchar.json", Deformation::corrections, Deformation::skinning},
      {"live_arm.vchar.json", Deformation::automatic, Deformation::live_mesh},
      {"live_arm.vchar.json", Deformation::corrections, Deformation::live_mesh},
      // live_arm's meshes carry no weights: Skinning only keeps their solve.
      {"live_arm.vchar.json", Deformation::skinning, Deformation::live_mesh},
      {"corrected_arm.vchar.json", Deformation::live_mesh, Deformation::corrections},
      {"both_arm.vchar.json", Deformation::automatic, Deformation::live_mesh},
      {"both_arm.vchar.json", Deformation::corrections, Deformation::corrections},
      {"both_arm.vchar.json", Deformation::skinning, Deformation::skinning},
  };
  for (const Case& entry : cases) {
    Loaded loaded;
    if (!load(directory, entry.file, loaded)) {
      VR_CHECK(false);
      continue;
    }
    Instance instance(loaded.character);
    instance.set_deformation(entry.requested);
    if (instance.deformation_in_effect() != entry.effect) {
      std::fprintf(stderr, "%s with mode %u: in effect %u, expected %u\n", entry.file,
                   static_cast<unsigned>(entry.requested), static_cast<unsigned>(instance.deformation_in_effect()),
                   static_cast<unsigned>(entry.effect));
      VR_CHECK(false);
    }
  }

  // Skinning only on a Both character draws neither the solve nor the corrections.
  Loaded both;
  if (load(directory, "both_arm.vchar.json", both)) {
    Instance instance(both.character);
    VR_CHECK(instance.set_action("sweep"));
    instance.set_frame(6.0);
    Pose live;
    Pose corrected;
    Pose skinned;
    instance.pose(live);
    instance.set_deformation(Deformation::corrections);
    instance.pose(corrected);
    instance.set_deformation(Deformation::skinning);
    instance.pose(skinned);
    VR_CHECK(skinned.vertices().size() == live.vertices().size());
    VR_CHECK(!same_vertices(skinned, live) && !same_vertices(skinned, corrected));
    for (const Vertex& vertex : skinned.vertices()) {
      VR_CHECK(std::isfinite(vertex.x) && std::isfinite(vertex.y));
    }
  }
  // A mesh with weights only is skinned the same way in every mode.
  Loaded weighted;
  if (load(directory, "weighted_arm.vchar.json", weighted)) {
    Instance instance(weighted.character);
    VR_CHECK(instance.set_action("bend"));
    instance.set_frame(6.0);
    Pose automatic;
    Pose skinned;
    instance.pose(automatic);
    instance.set_deformation(Deformation::skinning);
    instance.pose(skinned);
    VR_CHECK(same_vertices(automatic, skinned));
  }
}

void check_no_allocation(const std::string& directory) {
  Loaded both;
  if (!load(directory, "both_arm.vchar.json", both)) {
    VR_CHECK(false);
    return;
  }
  const Character& character = both.character;
  Instance instance(character);
  VR_CHECK(instance.set_action("sweep"));
  Pose pose;
  const std::uint32_t upper = character.find_node("Upper");
  VR_CHECK(upper != kNone);
  VR_CHECK(instance.set_bone_override(upper, BoneChannel::rotate, 20.0, 0.0, 0.5));
  instance.pose(pose);  // warm-up
  instance.set_deformation(Deformation::skinning);
  instance.pose(pose);
  const std::size_t before = allocations;
  double checksum = 0;
  for (int step = 0; step < 300; ++step) {
    instance.advance(1.0 / 60.0);
    VR_CHECK(instance.set_bone_override(upper, BoneChannel::rotate, step * 0.5, 0.0, 0.75));
    VR_CHECK(instance.set_bone_override(upper, BoneChannel::scale, 1.0, 1.1, 0.25));
    if (step % 50 == 0) {
      instance.clear_bone_overrides();
    }
    instance.set_deformation(static_cast<Deformation>(step % 4));
    instance.pose(pose);
    checksum += static_cast<double>(pose.vertices()[0].x) + static_cast<double>(instance.deformation_in_effect());
  }
  if (allocations != before) {
    std::fprintf(stderr, "posing with overrides allocated %zu times\n", allocations - before);
  }
  VR_CHECK(allocations == before);
  VR_CHECK(std::isfinite(checksum));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_bone_override_tests <samples directory>\n");
    return 2;
  }
  const std::string directory = argv[1];
  Loaded cutout;
  if (!load(directory, "cutout_minimal.vchar.json", cutout)) {
    return 1;
  }
  check_overrides(cutout.character);
  check_pose_sets(directory);  // GAME-022 integration
  check_deformation(directory);
  check_no_allocation(directory);
  return vecto_runtime::test::finish("vecto_runtime_bone_override_tests");
}
