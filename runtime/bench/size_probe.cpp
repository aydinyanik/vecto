// GAME-061: core size probe. A program that calls the runtime core's public API (loading,
// posing, the mixer, targets, controls, secondary motion, Live Mesh factoring, the batch
// entry point) and links nothing else, so the linker keeps exactly the core's machine code
// a game would ship. Built with VECTO_RUNTIME_SIZE_PROBE_EMPTY it does the file reading
// alone: the difference of the two programs' code sections is the core's size
// (docs/plans/game-character-runtime.md, section 8, "Core size").

#include <cstdint>
#include <fstream>
#include <iterator>
#include <vector>

#if !defined(VECTO_RUNTIME_SIZE_PROBE_EMPTY)
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime/pose_batch.hpp"
#endif

int main(int argc, char** argv) {
  if (argc < 2) {
    return 2;
  }
  std::ifstream file(argv[1], std::ios::binary);
  const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
#if defined(VECTO_RUNTIME_SIZE_PROBE_EMPTY)
  return bytes.empty() ? 1 : 0;
#else
  using namespace vecto_runtime;
  Character character;
  if (!Character::load(bytes, character).ok()) {
    return 1;
  }
  character.prepare_solve();
  Instance instance(character);
  Pose pose;
  instance.set_action_index(0);
  instance.set_deformation(Deformation::corrections);
  (void)instance.set_target("target", 1, 2);
  (void)instance.set_target_rotation("target", 30);
  (void)instance.set_control("control", 0.5);
  (void)instance.set_control("control", 0.5, 0.25);
  instance.secondary_motion().set_placement(1, 0, 0, 1, 10, 20);
  instance.secondary_motion().advance(1.0 / 60.0);
  Mixer& mixer = instance.mixer();
  (void)mixer.play(0, "walk");
  (void)mixer.queue(0, "idle");
  mixer.set_track_weight(1, 0.5);
  mixer.advance(1.0 / 60.0);
  instance.advance(1.0 / 60.0);
  PoseJob job{&instance, &pose};
  pose_jobs(std::span<const PoseJob>(&job, 1), 0, 1);
  double x = 0;
  double y = 0;
  (void)instance.control_value("control", x, y);
  instance.events().clear();
  return pose.vertices().empty() && pose.world().empty() ? 3 : 0;
#endif
}
