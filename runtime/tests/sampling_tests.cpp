// Sampling, forward kinematics and region quads against hand-computed values for the
// sample character runtime/samples/cutout_minimal.vchar.json.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime/sampling.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;

constexpr double kTolerance = 1e-4;
constexpr double kPi = 3.14159265358979323846;

double cos_degrees(double degrees) {
  return std::cos(degrees * kPi / 180.0);
}

double sin_degrees(double degrees) {
  return std::sin(degrees * kPi / 180.0);
}

void check_affine(const Affine& actual, double a, double b, double c, double d, double tx, double ty) {
  VR_CHECK_NEAR(actual.a, a, kTolerance);
  VR_CHECK_NEAR(actual.b, b, kTolerance);
  VR_CHECK_NEAR(actual.c, c, kTolerance);
  VR_CHECK_NEAR(actual.d, d, kTolerance);
  VR_CHECK_NEAR(actual.tx, tx, kTolerance);
  VR_CHECK_NEAR(actual.ty, ty, kTolerance);
}

void check_vertex(const Vertex& vertex, double x, double y, double u, double v) {
  VR_CHECK_NEAR(vertex.x, x, kTolerance);
  VR_CHECK_NEAR(vertex.y, y, kTolerance);
  VR_CHECK_NEAR(vertex.u, u, 1e-7);
  VR_CHECK_NEAR(vertex.v, v, 1e-7);
}

void bezier() {
  // Ease-in (0.42, 0, 1, 1): x(0.5) = 0.6575 and y(0.5) = 0.5.
  VR_CHECK_NEAR(bezier_progress(0.42, 0, 1, 1, 0.6575), 0.5, 1e-9);
  // x1 = 1/3, x2 = 2/3 make x(t) = t; then y(0.25) = 3 * 0.75 * 0.0625 + 0.25^3 = 0.15625.
  VR_CHECK_NEAR(bezier_progress(1.0 / 3.0, 0, 2.0 / 3.0, 1, 0.25), 0.15625, 1e-9);
  VR_CHECK(bezier_progress(0.25, 0, 0.75, 1, 0) == 0.0);
  VR_CHECK(bezier_progress(0.25, 0, 0.75, 1, 1) == 1.0);
  // Overshoot is kept: y1 = 2 gives y(0.5) = 3 * 0.25 * 0.5 * 2 + 3 * 0.5 * 0.25 + 0.125 = 1.25.
  VR_CHECK_NEAR(bezier_progress(1.0 / 3.0, 2, 2.0 / 3.0, 1, 0.5), 1.25, 1e-9);
}

void tracks(const Character& character) {
  const std::uint32_t walk = character.find_action("walk");
  const std::uint32_t idle = character.find_action("idle");
  const ActionRecord walk_action = character.action(walk);
  const ActionRecord idle_action = character.action(idle);
  const TrackRecord root_x = character.track(walk_action.first_track + 0);
  const TrackRecord arm_rotate = character.track(walk_action.first_track + 3);
  const TrackRecord head_attachment = character.track(walk_action.first_track + 4);
  const TrackRecord idle_rotate = character.track(idle_action.first_track);

  // Linear: 100 -> 148 over 24 frames.
  VR_CHECK_NEAR(sample_track(character, root_x, 6), 112, 1e-9);
  VR_CHECK_NEAR(sample_track(character, root_x, 0), 100, 1e-9);
  VR_CHECK_NEAR(sample_track(character, root_x, 24), 148, 1e-9);
  // Bezier (0.25, 0, 0.75, 1) is symmetric: at the middle of 90 -> 120 the value is 105.
  VR_CHECK_NEAR(sample_track(character, arm_rotate, 6), 105, 1e-9);
  VR_CHECK_NEAR(sample_track(character, arm_rotate, 12), 120, 1e-9);
  // Step keys hold until the next key's frame.
  VR_CHECK(sample_track(character, idle_rotate, 5.999) == -90.0);
  VR_CHECK(sample_track(character, idle_rotate, 6) == -85.0);
  VR_CHECK(sample_track(character, idle_rotate, 11) == -85.0);
  VR_CHECK(sample_track(character, head_attachment, 9.99) == 2.0);
  VR_CHECK(sample_track(character, head_attachment, 10) == 3.0);
  VR_CHECK(sample_track(character, head_attachment, 14) == 2.0);

  // Loop wraps at the duration; a one-shot action clamps.
  VR_CHECK_NEAR(action_frame(walk_action, 30), 6, 1e-12);
  VR_CHECK_NEAR(action_frame(walk_action, -6), 18, 1e-12);
  VR_CHECK_NEAR(action_frame(walk_action, 24), 0, 1e-12);
  VR_CHECK_NEAR(action_frame(idle_action, 20), 12, 1e-12);
  VR_CHECK_NEAR(action_frame(idle_action, -3), 0, 1e-12);
}

void setup_pose(const Character& character) {
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  VR_CHECK(pose.world().size() == 4);
  check_affine(pose.world()[0], 1, 0, 0, 1, 100, 200);
  check_affine(pose.world()[1], 0, -1, 1, 0, 100, 200);
  check_affine(pose.world()[2], 1, 0, 0, 1, 100, 170);

  VR_CHECK(pose.draws().size() == 3);
  VR_CHECK(pose.vertices().size() == 12);
  if (pose.draws().size() != 3 || pose.vertices().size() != 12) {
    return;
  }
  // Body: bone turned -90, attachment turned back +90; pivot (8, 32) of a 16 x 32 image.
  check_vertex(pose.vertices()[0], 92, 168, 0, 0);
  check_vertex(pose.vertices()[1], 92, 200, 0, 0.5);
  check_vertex(pose.vertices()[2], 108, 200, 0.25, 0.5);
  check_vertex(pose.vertices()[3], 108, 168, 0.25, 0);
  // Arm: joint at (100, 170), image 24 x 8 stored rotated at page (16, 0), pivot (0, 4).
  check_vertex(pose.vertices()[4], 100, 166, 0.375, 0);
  check_vertex(pose.vertices()[5], 100, 174, 0.25, 0);
  check_vertex(pose.vertices()[6], 124, 174, 0.25, 0.375);
  check_vertex(pose.vertices()[7], 124, 166, 0.375, 0.375);
  VR_CHECK_NEAR(pose.vertices()[4].g, 0.5, 1e-7);
  VR_CHECK_NEAR(pose.vertices()[4].b, 0.25, 1e-7);
  // Head: trimmed 16 x 16 at offset (1, 1) of an 18 x 18 image, pivot (9, 18).
  // Head frame: body joint (100, 200) turned -90, then (40, 0) turned +90 -> identity at (100, 160).
  check_vertex(pose.vertices()[8], 92, 143, 0.5, 0);
  check_vertex(pose.vertices()[10], 108, 159, 0.75, 0.25);

  const DrawItem& arm = pose.draws()[1];
  VR_CHECK(arm.slot == 1);
  VR_CHECK(arm.first_index == 6);
  VR_CHECK(arm.index_count == 6);
  const std::uint32_t expected[6] = {4, 5, 6, 4, 6, 7};
  for (std::uint32_t index = 0; index < 6; ++index) {
    VR_CHECK(pose.indices()[arm.first_index + index] == expected[index]);
  }
}

void walk_pose(const Character& character) {
  Instance instance(character);
  VR_CHECK(instance.set_action("walk"));
  instance.set_frame(12);
  Pose pose;
  instance.pose(pose);
  const double c = cos_degrees(-80);
  const double s = sin_degrees(-80);
  // root translate_x 124; body rotate -80 and stretch 1.25.
  check_affine(pose.world()[0], 1, 0, 0, 1, 124, 200);
  check_affine(pose.world()[1], c, s, -s, c, 124, 200);
  // arm: a child bone; its joint (30, 0) moves to (37.5, 0); total rotation -80 + 120 = 40.
  check_affine(pose.world()[2], cos_degrees(40), sin_degrees(40), -sin_degrees(40), cos_degrees(40),
               124 + 37.5 * c, 200 + 37.5 * s);
  // head: a group under the bone takes the carried frame body * scale(1.25, 1).
  check_affine(pose.world()[3], -s, c, -1.25 * c, -1.25 * s, 124 + 50 * c, 200 + 50 * s);

  // head slot shows head_blink between frames 10 and 14; arm alpha 1 -> 0.5 is 0.75.
  VR_CHECK(pose.draws().size() == 3);
  if (pose.draws().size() == 3) {
    VR_CHECK(pose.draws()[2].attachment == 3);
    VR_CHECK_NEAR(pose.vertices()[pose.indices()[pose.draws()[1].first_index]].a, 0.75, 1e-7);
  }

  // Time in seconds: 0.5 s at 24 fps is frame 12; advancing a full loop returns there.
  instance.set_time(0.5);
  VR_CHECK_NEAR(instance.frame(), 12, 1e-12);
  instance.advance(1.0);
  Pose later;
  instance.pose(later);
  check_affine(later.world()[2], pose.world()[2].a, pose.world()[2].b, pose.world()[2].c, pose.world()[2].d,
               pose.world()[2].tx, pose.world()[2].ty);
  VR_CHECK(!instance.set_action("run"));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_sampling_tests <samples directory>\n");
    return 2;
  }
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(std::string(argv[1]) + "/cutout_minimal.vchar.json", bytes, character, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  bezier();
  tracks(character);
  setup_pose(character);
  walk_pose(character);
  return vecto_runtime::test::finish("sampling");
}
