// GAME-061: nothing runs when nothing changed. A pose whose world transforms, slots, In
// Front values and deformation mode equal those of the output its Pose already holds runs
// no Live Mesh solve, no corrections, no skinning and writes no vertex, and says so
// (Instance::last_pose_changed). Counted with Instance::work().

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;

template <class T>
void append(std::vector<std::uint8_t>& out, std::span<const T> values) {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(values.data());
  out.insert(out.end(), bytes, bytes + values.size_bytes());
}

std::vector<std::uint8_t> bytes_of(const Pose& pose) {
  std::vector<std::uint8_t> out;
  append(out, pose.world());
  append(out, pose.vertices());
  append(out, pose.indices());
  append(out, pose.draws());
  return out;
}

bool load(const std::string& path, std::vector<std::uint8_t>& bytes, Character& character) {
  std::string error;
  if (!tools::load_any(path, bytes, character, error)) {
    std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
    return false;
  }
  return true;
}

// A held frame poses once, then repeats without solving, skinning or writing; the output
// stays the bits a fresh instance computes; a new frame works again.
void held_frame(const Character& character, Deformation mode, const char* name) {
  Instance instance(character);
  instance.set_action_index(0);
  instance.set_deformation(mode);
  Pose pose;
  instance.set_frame(3);
  instance.pose(pose);
  VR_CHECK(instance.last_pose_changed());
  const Instance::Work first = instance.work();
  VR_CHECK(first.poses == 1 && first.outputs == 1 && first.meshes > 0);
  const std::vector<std::uint8_t> held = bytes_of(pose);
  for (int repeat = 0; repeat < 10; ++repeat) {
    instance.set_frame(3);
    instance.pose(pose);
    VR_CHECK(!instance.last_pose_changed());
  }
  const Instance::Work after = instance.work();
  VR_CHECK(after.poses == 11);
  VR_CHECK(after.outputs == first.outputs);
  VR_CHECK(after.mesh_solves == first.mesh_solves);
  VR_CHECK(after.meshes == first.meshes);
  VR_CHECK(bytes_of(pose) == held);

  Instance fresh(character);
  fresh.set_action_index(0);
  fresh.set_deformation(mode);
  fresh.set_frame(3);
  Pose fresh_pose;
  fresh.pose(fresh_pose);
  VR_CHECK(bytes_of(fresh_pose) == held);

  instance.set_frame(4);
  instance.pose(pose);
  VR_CHECK(instance.last_pose_changed());
  VR_CHECK(instance.work().outputs == first.outputs + 1);
  VR_CHECK(instance.work().meshes > first.meshes);
  std::printf("%s: 10 held poses: %llu solves, %llu meshes, %llu outputs in total\n", name,
              static_cast<unsigned long long>(after.mesh_solves), static_cast<unsigned long long>(after.meshes),
              static_cast<unsigned long long>(after.outputs));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_sleep_tests <samples directory>\n");
    return 2;
  }
  const std::string samples = argv[1];
  std::vector<std::uint8_t> live_bytes;
  Character live;
  std::vector<std::uint8_t> corrected_bytes;
  Character corrected;
  std::vector<std::uint8_t> both_bytes;
  Character both;
  std::vector<std::uint8_t> hair_bytes;
  Character hair;
  if (!load(samples + "/live_arm.vchar.json", live_bytes, live) ||
      !load(samples + "/corrected_arm.vchar.json", corrected_bytes, corrected) ||
      !load(samples + "/both_arm.vchar.json", both_bytes, both) ||
      !load(samples + "/spring_hair.vchar.json", hair_bytes, hair)) {
    return 1;
  }
  held_frame(live, Deformation::automatic, "live_arm (Live Mesh)");
  held_frame(corrected, Deformation::automatic, "corrected_arm (corrections)");
  held_frame(both, Deformation::live_mesh, "both_arm (Live Mesh)");
  held_frame(both, Deformation::corrections, "both_arm (corrections)");
  {
    // A Live Mesh pose solves its binding once per changed pose.
    Instance instance(live);
    instance.set_action_index(0);
    Pose pose;
    instance.set_frame(2);
    instance.pose(pose);
    VR_CHECK(instance.work().mesh_solves == 1);
    instance.pose(pose);
    VR_CHECK(instance.work().mesh_solves == 1);
  }
  {
    // Another Instance writing into the same Pose wakes the first one: its output is no
    // longer in the Pose.
    Instance first(live);
    Instance second(live);
    first.set_action_index(0);
    second.set_action_index(0);
    Pose pose;
    first.set_frame(1);
    first.pose(pose);
    const std::vector<std::uint8_t> mine = bytes_of(pose);
    second.set_frame(5);
    second.pose(pose);
    VR_CHECK(bytes_of(pose) != mine);
    first.pose(pose);
    VR_CHECK(first.last_pose_changed());
    VR_CHECK(bytes_of(pose) == mine);
    // A different Pose object is always written.
    Pose other;
    first.pose(other);
    VR_CHECK(first.last_pose_changed());
    VR_CHECK(bytes_of(other) == mine);
  }
  {
    // A paused character with springs: while no time passes, nothing after the world
    // transforms runs; when time passes, the springs settle only if a step leaves every
    // frame bit for bit as it was (counted, not required).
    Instance instance(hair);
    instance.set_action_index(0);
    Pose pose;
    instance.set_frame(10);
    for (int step = 0; step < 120; ++step) {
      instance.secondary_motion().advance(1.0 / 60.0);
      instance.pose(pose);
    }
    const std::uint64_t outputs = instance.work().outputs;
    for (int repeat = 0; repeat < 20; ++repeat) {
      instance.pose(pose);  // no time passed
      VR_CHECK(!instance.last_pose_changed());
    }
    VR_CHECK(instance.work().outputs == outputs);
    std::uint64_t settled_at = 0;
    for (int step = 1; step <= 60 * 60; ++step) {
      instance.secondary_motion().advance(1.0 / 60.0);
      instance.pose(pose);
      if (!instance.last_pose_changed() && settled_at == 0) {
        settled_at = static_cast<std::uint64_t>(step);
      }
    }
    std::printf("spring_hair paused at frame 10: %s\n",
                settled_at != 0 ? ("output unchanged from step " + std::to_string(settled_at) + " (1/60 s steps)").c_str()
                                : "the springs did not reach a bitwise still pose within 60 s");
  }
  // Inputs merged after GAME-061 began (GAME-052): each one wakes a held instance when it
  // changes, and lets it sleep when it is set again to the same value.
  {
    // A bone override (applied before forward kinematics, so it reaches the key through the
    // node frames).
    Instance instance(live);
    instance.set_action_index(0);
    instance.set_frame(3);
    Pose pose;
    instance.pose(pose);
    instance.pose(pose);
    VR_CHECK(!instance.last_pose_changed());
    std::uint32_t bone = kNone;
    for (std::uint32_t node = 0; node < live.node_count() && bone == kNone; ++node) {
      if (live.node(node).kind == static_cast<std::uint32_t>(NodeKind::bone)) {
        bone = node;
      }
    }
    VR_CHECK(bone != kNone);
    const std::uint64_t solves = instance.work().mesh_solves;
    VR_CHECK(instance.set_bone_override(bone, BoneChannel::rotate, 25, 0, 1));
    instance.pose(pose);
    VR_CHECK(instance.last_pose_changed());
    VR_CHECK(instance.work().mesh_solves == solves + 1);
    VR_CHECK(instance.set_bone_override(bone, BoneChannel::rotate, 25, 0, 1));
    instance.pose(pose);
    VR_CHECK(!instance.last_pose_changed());
    VR_CHECK(instance.work().mesh_solves == solves + 1);
    VR_CHECK(instance.clear_bone_override(bone));
    instance.pose(pose);
    VR_CHECK(instance.last_pose_changed());
  }
  {
    // The Skinning Only deformation mode (part of the key with the other modes).
    Instance instance(corrected);
    instance.set_action_index(0);
    instance.set_frame(3);
    Pose pose;
    instance.pose(pose);
    const std::uint64_t meshes = instance.work().meshes;
    instance.set_deformation(Deformation::skinning);
    instance.pose(pose);
    VR_CHECK(instance.last_pose_changed());
    VR_CHECK(instance.work().meshes > meshes);
    const std::uint64_t skinned = instance.work().meshes;
    instance.set_deformation(Deformation::skinning);
    instance.pose(pose);
    VR_CHECK(!instance.last_pose_changed());
    VR_CHECK(instance.work().meshes == skinned);
    instance.set_deformation(Deformation::automatic);
    instance.pose(pose);
    VR_CHECK(instance.last_pose_changed());
  }
  {
    // GAME-014: a Curve Follow mesh. Everything its stage reads (joint and carried frames, so the
    // Bones' stretch too) is in the key: a held frame builds no spine, a moved Bone wakes it.
    std::vector<std::uint8_t> follow_bytes;
    Character follow;
    VR_CHECK(load(std::string(argv[1]) + "/tail_follow.vchar.json", follow_bytes, follow));
    Instance instance(follow);
    VR_CHECK(instance.set_action("wave"));
    instance.set_frame(4);
    Pose pose;
    instance.pose(pose);
    const Instance::Work first = instance.work();
    VR_CHECK(first.follow_spines == 1);
    instance.pose(pose);
    VR_CHECK(!instance.last_pose_changed());
    VR_CHECK(instance.work().follow_spines == first.follow_spines && instance.work().outputs == first.outputs);
    instance.set_frame(5);
    instance.pose(pose);
    VR_CHECK(instance.last_pose_changed());
    VR_CHECK(instance.work().follow_spines == first.follow_spines + 1);
  }
  return vecto_runtime::test::finish("sleep");
}
