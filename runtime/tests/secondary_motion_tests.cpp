// GAME-021: stateful constraints (Spring, Delay, Spring Chain): round trips, validation, the
// game-facing rules (reset, pre-roll, teleport, world gravity, a moved character), frame-rate
// independence and no allocation per pose after warm-up. Conformance with Vecto's own history
// at its fixed step is checked by the samples' references (spring_hair) and by Vecto's
// vecto.game.secondary.
//
// Frame-rate test: the character moves along the same path (a sine of 160 units at 0.7 Hz
// and a turn) while the game advances it at 30, 60 and 144 frames per second; at every
// common time (each 1/6 s over 3 s) every node's position lies within kFrameRateTolerance of
// the 144 Hz run (measured: 60 Hz 0.72 units, 30 Hz 1.25 units).

#include "check.hpp"
#include "vecto_runtime/constraint_stateful.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <numbers>
#include <string>
#include <vector>

namespace {

std::size_t allocations = 0;

void* counted(std::size_t size) {
  ++allocations;
  if (void* block = std::malloc(size == 0 ? 1 : size)) {
    return block;
  }
  throw std::bad_alloc();
}

}  // namespace

void* operator new(std::size_t size) {
  return counted(size);
}

void* operator new[](std::size_t size) {
  return counted(size);
}

void operator delete(void* block) noexcept {
  std::free(block);
}

void operator delete[](void* block) noexcept {
  std::free(block);
}

void operator delete(void* block, std::size_t) noexcept {
  std::free(block);
}

void operator delete[](void* block, std::size_t) noexcept {
  std::free(block);
}

namespace {

using namespace vecto_runtime;
using tools::CharacterData;

constexpr double kFrameRateTolerance = 1.5;  // units, on a 160-unit move and a 20-degree sway

NodeRecord node(CharacterData& data, const char* name, std::uint32_t parent, NodeKind kind, float x, float y,
                float rotate = 0, float length = 40) {
  NodeRecord record{};
  record.id = data.intern(std::string("id-") + name);
  record.name = data.intern(name);
  record.parent = parent;
  record.kind = static_cast<std::uint32_t>(kind);
  record.translate_x = x;
  record.translate_y = y;
  record.rotate = rotate;
  record.scale_x = 1;
  record.scale_y = 1;
  record.length = kind == NodeKind::bone ? length : bone_default::length;
  record.stretch = bone_default::stretch;
  record.preserve_area = bone_default::preserve_area;
  record.max_width_change = bone_default::max_width_change;
  record.joint_sharpness = bone_default::joint_sharpness;
  record.joint_bias = bone_default::joint_bias;
  record.limit_min = bone_default::limit_min;
  record.limit_max = bone_default::limit_max;
  record.in_front = bone_default::in_front;
  return record;
}

ConstraintRecord entry(CharacterData& data, const char* name, ConstraintKind kind, std::uint32_t owner) {
  ConstraintRecord record{};
  record.id = data.intern(std::string("tag-") + name);
  record.name = data.intern(name);
  record.kind = static_cast<std::uint32_t>(kind);
  record.owner = owner;
  record.strength = 1;
  record.first_target = static_cast<std::uint32_t>(data.constraint_targets.size());
  record.end_bone = kNone;
  record.end_target = kNone;
  record.bend_target = kNone;
  return record;
}

enum Node : std::uint32_t { root, head, antenna, tag, hair_1, hair_2, hair_3, tail_1, tail_2 };

// root > head > antenna (Spring), head > tag (Delay 0.2 s), head > hair 1 > 2 > 3 (a Spring
// Chain in world space, gravity, Pre-roll 0.5 s), head > tail 1 > 2 (a local Spring Chain,
// tail 2 limited). No action: only the game moves it.
CharacterData critter() {
  CharacterData data;
  data.info.name = data.intern("critter");
  data.info.exporter = data.intern("secondary_motion_tests");
  data.info.exporter_version = data.intern("1");
  data.info.source_hash = data.intern("0");
  data.info.frame_rate = 30;
  data.nodes.push_back(node(data, "root", kNone, NodeKind::group, 0, 0));
  data.nodes.push_back(node(data, "head", root, NodeKind::group, 0, -50));
  data.nodes.push_back(node(data, "antenna", head, NodeKind::group, 10, -30));
  data.nodes.push_back(node(data, "tag", head, NodeKind::group, 30, 0));
  data.nodes.push_back(node(data, "hair 1", head, NodeKind::bone, -10, 0, 0));
  data.nodes.push_back(node(data, "hair 2", hair_1, NodeKind::bone, 40, 0, 10, 35));
  data.nodes.push_back(node(data, "hair 3", hair_2, NodeKind::bone, 35, 0, 5, 30));
  data.nodes.push_back(node(data, "tail 1", head, NodeKind::bone, 20, 10, 20, 30));
  data.nodes.push_back(node(data, "tail 2", tail_1, NodeKind::bone, 30, 0, 15, 25));
  data.nodes[tail_2].flags |= kNodeFlagLimit;
  data.nodes[tail_2].limit_min = -20;
  data.nodes[tail_2].limit_max = 40;
  data.bone_rests.assign(data.nodes.size(), 0.0f);
  data.bone_rests[tail_2] = 15;

  auto spring = entry(data, "bob", ConstraintKind::spring, antenna);
  spring.flags = kConstraintPositionX | kConstraintPositionY | kConstraintRotation;
  spring.params[stateful_param::frequency] = 2.5f;
  spring.params[stateful_param::damping] = 0.25f;
  spring.params[stateful_param::max_distance] = 40;
  data.constraints.push_back(spring);
  auto delay = entry(data, "trail", ConstraintKind::delay, tag);
  delay.flags = kConstraintPositionX | kConstraintPositionY;
  delay.params[stateful_param::delay] = 0.2f;
  data.constraints.push_back(delay);
  auto hair = entry(data, "hair", ConstraintKind::spring_chain, hair_1);
  hair.end_bone = hair_3;
  float* p = hair.params;
  p[stateful_param::frequency_root] = 1.5f;
  p[stateful_param::frequency_tip] = 0.75f;
  p[stateful_param::damping_root] = 0.5f;
  p[stateful_param::damping_tip] = 0.25f;
  p[stateful_param::gravity_root] = 2000;
  p[stateful_param::gravity_tip] = 3000;
  p[stateful_param::max_angle_root] = 60;
  p[stateful_param::max_angle_tip] = 45;
  p[stateful_param::gravity_angle] = 90;
  p[stateful_param::drag] = 0.5f;
  p[stateful_param::stretch] = 0.25f;
  p[stateful_param::pre_roll] = 0.5f;
  data.constraints.push_back(hair);
  auto tail = entry(data, "tail", ConstraintKind::spring_chain, tail_1);
  tail.end_bone = tail_2;
  tail.flags = kConstraintLocal;
  tail.params[stateful_param::frequency_root] = 2;
  tail.params[stateful_param::frequency_tip] = 2;
  tail.params[stateful_param::damping_root] = 0.4f;
  tail.params[stateful_param::damping_tip] = 0.4f;
  tail.params[stateful_param::gravity_root] = 200;
  tail.params[stateful_param::gravity_tip] = 200;
  tail.params[stateful_param::gravity_angle] = 90;
  data.constraints.push_back(tail);
  return data;
}

Character load(const std::vector<std::uint8_t>& bytes) {
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  return character;
}

// The game's placement at time t: a sideways sine and a slow turn.
void place(Instance& instance, double t, double turn_degrees = 0) {
  const double x = 160 * std::sin(2 * std::numbers::pi * 0.7 * t);
  const double turn = (turn_degrees + 20 * std::sin(1.3 * t)) * std::numbers::pi / 180;
  instance.secondary_motion().set_placement(std::cos(turn), std::sin(turn), -std::sin(turn), std::cos(turn), x + 400,
                                            300);
}

double largest_difference(const Pose& a, const std::vector<Affine>& b) {
  double most = 0;
  for (std::size_t i = 0; i < b.size(); ++i) {
    most = std::max({most, std::abs(double(a.world()[i].tx) - b[i].tx), std::abs(double(a.world()[i].ty) - b[i].ty)});
  }
  return most;
}

std::vector<Affine> copy(const Pose& pose) {
  return {pose.world().begin(), pose.world().end()};
}

void round_trips(const CharacterData& data) {
  const std::string json = tools::write_json(data);
  CharacterData read;
  std::string error;
  VR_CHECK(tools::read_json(json, read, error));
  VR_CHECK(tools::write_json(read) == json);
  const auto bytes = tools::encode_binary(data);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  VR_CHECK((character.required_features() & feature::stateful_constraints) != 0);
  VR_CHECK(tools::encode_binary(tools::decode_character(character)) == bytes);
  VR_CHECK(tools::write_json(tools::decode_character(character)) == json);
  VR_CHECK(json.find("\"kind\": \"spring_chain\"") != std::string::npos);
  VR_CHECK(json.find("\"kind\": \"delay\"") != std::string::npos);
}

void rejects(const CharacterData& data) {
  Character character;
  // Without feature bit 8.
  auto bytes = tools::encode_binary(data);
  std::uint64_t required = 0;
  std::memcpy(&required, bytes.data() + 8, sizeof(required));
  required &= ~feature::stateful_constraints;
  std::memcpy(bytes.data() + 8, &required, sizeof(required));
  VR_CHECK(Character::load(bytes, character).error == LoadError::invalid_data);
  // An end Bone that is not below the chain's root.
  auto loose = data;
  loose.constraints[2].end_bone = tail_2;
  VR_CHECK(Character::load(tools::encode_binary(loose), character).error == LoadError::invalid_data);
  // A Spring naming an end Bone, a Delay of more than a minute, an unused param.
  auto named = data;
  named.constraints[0].end_bone = hair_1;
  VR_CHECK(Character::load(tools::encode_binary(named), character).error == LoadError::invalid_data);
  auto slow = data;
  slow.constraints[1].params[stateful_param::delay] = 61;
  VR_CHECK(Character::load(tools::encode_binary(slow), character).error == LoadError::invalid_data);
  auto extra = data;
  extra.constraints[0].params[7] = 1;
  VR_CHECK(Character::load(tools::encode_binary(extra), character).error == LoadError::invalid_data);
}

// Reset, pre-roll, a moved character, teleport and world gravity.
void rules(const std::vector<std::uint8_t>& bytes) {
  const Character character = load(bytes);
  Pose pose;
  Pose reference;
  // At rest after a reset, without pre-roll: the pose without secondary motion.
  {
    Instance plain(character);
    plain.secondary_motion().set_preroll(0);
    plain.pose(reference);
    CharacterData off = tools::decode_character(character);
    for (auto& record : off.constraints) {
      record.strength = 0;
    }
    const auto still_bytes = tools::encode_binary(off);  // the Character reads these in place
    const Character still = load(still_bytes);
    Instance none(still);
    none.pose(pose);
    VR_CHECK(largest_difference(pose, copy(reference)) < 1e-3);
  }
  Instance instance(character);
  place(instance, 0);
  instance.pose(pose);
  const auto spawned = copy(pose);
  // Pre-roll lets the hair hang lower than its animated rest.
  VR_CHECK(spawned[hair_3].ty - reference.world()[hair_3].ty > 1);
  // Moving the character swings the hair, the antenna and the tag.
  for (int frame = 1; frame <= 15; ++frame) {
    place(instance, frame / 60.0);
    instance.secondary_motion().advance(1.0 / 60.0);
    instance.pose(pose);
  }
  VR_CHECK(std::abs(pose.world()[antenna].tx - spawned[antenna].tx) > 1);
  VR_CHECK(std::abs(pose.world()[tag].tx - spawned[tag].tx) > 1);
  VR_CHECK(std::abs(pose.world()[hair_3].tx - spawned[hair_3].tx) > 1);
  // A reset starts it at rest again, after the pre-roll.
  instance.secondary_motion().reset();
  instance.pose(pose);
  VR_CHECK(largest_difference(pose, spawned) < 1e-3);
  // A jump past the teleport distance does the same; a jump without one whips.
  instance.secondary_motion().set_teleport_distance(100);
  instance.secondary_motion().set_placement(1, 0, 0, 1, 2000, 300);
  instance.secondary_motion().advance(1.0 / 60.0);
  instance.pose(pose);
  VR_CHECK(largest_difference(pose, spawned) < 1e-3);
  instance.secondary_motion().set_teleport_distance(0);
  instance.secondary_motion().set_placement(1, 0, 0, 1, 1000, 300);
  instance.secondary_motion().advance(1.0 / 60.0);
  instance.pose(pose);
  VR_CHECK(largest_difference(pose, spawned) > 5);
  // Rotated by a quarter turn: gravity turns with the character, unless world gravity is on.
  Instance turned(character);
  turned.secondary_motion().set_placement(0, 1, -1, 0, 0, 0);
  turned.secondary_motion().set_preroll(4);
  turned.pose(pose);
  const auto character_gravity = copy(pose);
  Instance upright(character);
  upright.secondary_motion().set_preroll(4);
  upright.pose(pose);
  VR_CHECK(largest_difference(pose, character_gravity) < 1e-3);
  turned.secondary_motion().set_world_gravity(true);
  turned.secondary_motion().reset();
  turned.pose(pose);
  VR_CHECK(largest_difference(pose, character_gravity) > 5);
  // A Delay follows the character's path 0.2 s late: at a steady speed it trails by speed x 0.2.
  Instance steady(character);
  for (int frame = 0; frame <= 60; ++frame) {
    steady.secondary_motion().set_placement(1, 0, 0, 1, 300.0 * frame / 60.0, 0);
    if (frame > 0) {
      steady.secondary_motion().advance(1.0 / 60.0);
    }
    steady.pose(pose);
  }
  const double trail = pose.world()[tag].tx - (pose.world()[head].tx + 30);
  VR_CHECK(std::abs(trail + 300 * 0.2) < 1e-3);
}

// The same motion advanced at 30, 60 and 144 Hz lands within kFrameRateTolerance.
void frame_rates(const std::vector<std::uint8_t>& bytes) {
  const Character character = load(bytes);
  std::vector<std::vector<Affine>> runs[3];
  const int rates[3] = {144, 60, 30};
  for (int r = 0; r < 3; ++r) {
    Instance instance(character);
    Pose pose;
    place(instance, 0);
    instance.pose(pose);
    const int frames = rates[r] * 3;
    for (int frame = 1; frame <= frames; ++frame) {
      place(instance, static_cast<double>(frame) / rates[r]);
      instance.secondary_motion().advance(1.0 / rates[r]);
      instance.pose(pose);
      if (frame % (rates[r] / 6) == 0) {
        runs[r].push_back(copy(pose));
      }
    }
  }
  double worst[2] = {0, 0};
  for (int r = 1; r < 3; ++r) {
    VR_CHECK(runs[r].size() == runs[0].size());
    for (std::size_t sample = 0; sample < runs[0].size() && sample < runs[r].size(); ++sample) {
      for (std::size_t i = 0; i < runs[0][sample].size(); ++i) {
        worst[r - 1] = std::max({worst[r - 1], std::abs(double(runs[r][sample][i].tx) - runs[0][sample][i].tx),
                                 std::abs(double(runs[r][sample][i].ty) - runs[0][sample][i].ty)});
      }
    }
  }
  std::printf("frame rates: largest difference to 144 Hz: 60 Hz %.6f units, 30 Hz %.6f units\n", worst[0], worst[1]);
  VR_CHECK(worst[0] <= kFrameRateTolerance && worst[1] <= kFrameRateTolerance);
}

// No allocation per pose after warm-up: moving, resetting and teleporting.
void no_allocation(const std::vector<std::uint8_t>& bytes) {
  const Character character = load(bytes);
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  const std::size_t before = allocations;
  double checksum = 0;
  instance.secondary_motion().set_teleport_distance(500);
  for (int frame = 1; frame <= 1000; ++frame) {
    place(instance, frame / 60.0);
    if (frame % 250 == 0) {
      instance.secondary_motion().reset();
    }
    instance.secondary_motion().advance(frame % 7 == 0 ? 1.0 / 24.0 : 1.0 / 60.0);
    instance.pose(pose);
    checksum += pose.world()[hair_3].tx;
  }
  VR_CHECK(allocations == before);
  VR_CHECK(std::isfinite(checksum));
}

}  // namespace

int main() {
  const CharacterData data = critter();
  round_trips(data);
  rejects(data);
  const auto bytes = tools::encode_binary(data);
  rules(bytes);
  frame_rates(bytes);
  no_allocation(bytes);
  return vecto_runtime::test::finish("vecto_runtime.secondary_motion");
}
