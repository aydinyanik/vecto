// Posing allocates nothing after warm-up. Global operator new is replaced by a
// counting allocator for this executable only.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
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

int main(int argc, char** argv) {
  using namespace vecto_runtime;
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_allocation_tests <samples directory>\n");
    return 2;
  }
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(std::string(argv[1]) + "/cutout_minimal.vchar.json", bytes, character, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("walk"));
  instance.pose(pose);  // warm-up: the pose buffers reach their size

  const std::size_t before = allocations;
  double checksum = 0;
  std::size_t fired = 0;  // GAME-031
  for (int step = 0; step < 1000; ++step) {
    if (step == 500) {
      VR_CHECK(instance.set_action("idle"));
    }
    instance.advance(1.0 / 60.0);
    instance.pose(pose);
    checksum += pose.world()[2].tx + static_cast<double>(pose.vertices().size());
    // GAME-031: walk's footstep keys fire and are drained without allocating.
    fired += instance.events().events().size();
    instance.events().clear();
  }
  VR_CHECK(fired > 0);
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "pose allocated %zu times after warm-up\n", during);
  }
  VR_CHECK(checksum > 0);

  // GAME-020: the constraint program and targets the game sets allocate nothing either.
  std::vector<std::uint8_t> arm_bytes;
  Character arm;
  if (!tools::load_any(std::string(argv[1]) + "/ik_arm.vchar.json", arm_bytes, arm, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  Instance arm_instance(arm);
  VR_CHECK(arm.constraint_count() > 0 && arm.action_count() > 0);
  arm_instance.set_action_index(0);
  const std::uint32_t target = arm.constraint(arm.constraint_count() - 1).end_target;
  const std::string target_name(arm.string(arm.node(target).name));
  VR_CHECK(arm_instance.set_target(target_name, 300, 200));
  arm_instance.pose(pose);  // warm-up
  const std::size_t arm_before = allocations;
  for (int step = 0; step < 1000; ++step) {
    (void)arm_instance.set_target(target_name, 250 + step % 100, 150 + step % 70);
    arm_instance.advance(1.0 / 60.0);
    arm_instance.pose(pose);
  }
  const std::size_t arm_during = allocations - arm_before;
  VR_CHECK(arm_during == 0);
  if (arm_during != 0) {
    std::fprintf(stderr, "a constrained pose allocated %zu times after warm-up\n", arm_during);
  }
  // GAME-030: several mixer tracks (a crossfade, a queue, an additive track at half
  // weight) also pose without allocating once the tracks and queues exist.
  {
    Instance mixed(character);
    Mixer& mixer = mixed.mixer();
    mixer.set_default_mix(0.2);
    VR_CHECK(mixer.set_mix("walk", "idle", 0.3));
    VR_CHECK(mixer.play(0, "walk"));
    VR_CHECK(mixer.queue(0, "idle"));
    VR_CHECK(mixer.play(1, "walk"));
    mixer.set_track_additive(1, true);
    mixer.set_track_weight(1, 0.5);
    VR_CHECK(mixer.play(2, "idle"));
    mixer.set_track_weight(2, 0.25);
    mixed.pose(pose);  // warm-up
    const std::size_t mixer_before = allocations;
    for (int step = 0; step < 1000; ++step) {
      if (step % 100 == 50) {
        VR_CHECK(mixer.play(0, step % 200 == 50 ? "walk" : "idle"));
        VR_CHECK(mixer.queue(0, "walk"));
      }
      mixer.advance(1.0 / 60.0);
      mixed.pose(pose);
      checksum += pose.world()[2].tx;
      mixed.events().clear();  // GAME-031: drained every frame, as a binding does
    }
    const std::size_t mixer_during = allocations - mixer_before;
    VR_CHECK(mixer_during == 0);
    if (mixer_during != 0) {
      std::fprintf(stderr, "mixed pose allocated %zu times after warm-up\n", mixer_during);
    }
  }
  // GAME-061: every sample and every feature combination it offers: each action alone (both
  // data sets of a Both file), a crossfade into the next action through the mixer, the game's
  // control values and constraint targets, secondary motion stepped, and every pose repeated
  // unchanged (the sleep path). A first pass over the same sequence warms the buffers; the
  // second must not allocate.
  {
    const char* names[] = {"bone_arm",     "bone_arm_crossfade", "both_arm",    "corrected_arm",
                           "cutout_minimal", "drawing_swap",     "face_pose",   "fold_arm",
                           "fold_arm_crossfade", "group_rig",    "ik_arm",      "lever",
                           "live_arm",     "mesh_minimal",       "rail_ride",   "sequence_minimal",
                           "spring_hair",  "weighted_arm"};
    std::size_t combinations = 0;
    for (const char* name : names) {
      std::vector<std::uint8_t> sample_bytes;
      Character sample;
      if (!tools::load_any(std::string(argv[1]) + "/" + name + ".vchar.json", sample_bytes, sample, error)) {
        std::fprintf(stderr, "%s: %s\n", name, error.c_str());
        return 1;
      }
      const std::uint32_t actions = sample.action_count();
      std::vector<Deformation> modes{Deformation::automatic};
      if (sample.corrected_mesh_count() > 0 && sample.solve_binding_count() > 0) {
        modes = {Deformation::live_mesh, Deformation::corrections};
      }
      for (const Deformation mode : modes) {
        for (std::uint32_t action = 0; action < std::max<std::uint32_t>(actions, 1); ++action) {
          for (const bool mixed : {false, true}) {
            if (mixed && actions < 2) {
              continue;
            }
            ++combinations;
            Instance played(sample);
            played.set_deformation(mode);
            const std::uint32_t chosen = actions == 0 ? kNone : action;
            const double duration = actions == 0 ? 1.0 : static_cast<double>(sample.action(chosen).duration);
            // One pass: 2 x duration frames in half-frame steps (a one-shot action reaches its
            // end and holds it).
            const auto pass = [&] {
              if (mixed) {
                Mixer& track_mixer = played.mixer();
                track_mixer.set_default_mix(0.25);
                VR_CHECK(track_mixer.play(0, chosen));
                VR_CHECK(track_mixer.queue(0, (chosen + 1) % actions));
              } else {
                played.set_action_index(chosen);
              }
              for (int step = 0; step <= static_cast<int>(duration * 4.0); ++step) {
                if (mixed) {
                  played.mixer().advance(1.0 / 60.0);
                } else {
                  played.set_frame(static_cast<double>(step) * 0.5);
                }
                for (std::uint32_t control = 0; control < sample.control_count(); ++control) {
                  const ControlRecord control_record = sample.control(control);
                  const double share = static_cast<double>(step % 5) / 4.0;
                  (void)played.set_control(sample.string(control_record.name),
                                           control_record.minimum_x +
                                               (control_record.maximum_x - control_record.minimum_x) * share);
                }
                for (std::uint32_t entry = 0; entry < sample.constraint_count(); ++entry) {
                  const std::uint32_t goal = sample.constraint(entry).end_target;
                  if (goal != kNone) {
                    (void)played.set_target(sample.string(sample.node(goal).name), 200.0 + step % 7,
                                            100.0 + step % 3);
                  }
                }
                played.secondary_motion().advance(1.0 / 60.0);
                played.pose(pose);
                played.pose(pose);  // nothing changed: the sleep path
                played.events().clear();
              }
            };
            pass();
            const std::size_t sample_before = allocations;
            pass();
            const std::size_t sample_during = allocations - sample_before;
            VR_CHECK(sample_during == 0);
            if (sample_during != 0) {
              std::fprintf(stderr, "%s, action %u%s, deformation %u: %zu allocations after warm-up\n", name, action,
                           mixed ? " crossfading" : "", static_cast<unsigned>(mode), sample_during);
            }
          }
        }
      }
    }
    std::printf("allocation: %zu sample combinations posed twice without allocating on the second pass\n",
                combinations);
  }
  return vecto_runtime::test::finish("allocation");
}
