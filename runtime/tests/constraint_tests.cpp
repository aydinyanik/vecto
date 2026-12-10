// GAME-020: the constraint program (chunk CNST): round trips, validation and the
// interpreter (IK Chain reach and stretch, Aim, Distance, a Strength track and targets the
// game sets). Conformance with Vecto is checked by the samples' references.

#include "check.hpp"
#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cmath>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;
using tools::CharacterData;

constexpr double kDegrees = 180.0 / std::numbers::pi;

NodeRecord node(CharacterData& data, const char* name, std::uint32_t parent, NodeKind kind, float x, float y,
                float rotate = 0) {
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
  record.length = kind == NodeKind::bone ? 100.0f : bone_default::length;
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

void target(CharacterData& data, ConstraintRecord& record, std::uint32_t node, float weight = 1) {
  data.constraint_targets.push_back({node, weight, 0, 0, 0, 1, 1});
  ++record.target_count;
}

// root > upper > lower (two Bones), root > hand_ik, root > aimer, root > follower, and the
// external target ball. IK on upper to lower with stretch; aimer aims at ball; follower
// keeps 50 units from hand_ik; the action "fade" keys the IK's Strength from 0 to 1.
CharacterData arm() {
  CharacterData data;
  data.info.name = data.intern("arm");
  data.info.exporter = data.intern("constraint_tests");
  data.info.exporter_version = data.intern("1");
  data.info.source_hash = data.intern("0");
  data.info.frame_rate = 24;
  data.nodes.push_back(node(data, "root", kNone, NodeKind::group, 0, 0));
  data.nodes.push_back(node(data, "upper", 0, NodeKind::bone, 0, 0));
  data.nodes.push_back(node(data, "lower", 1, NodeKind::bone, 100, 0, 30));
  data.nodes.push_back(node(data, "hand_ik", 0, NodeKind::group, 150, 50));
  data.nodes.push_back(node(data, "aimer", 0, NodeKind::group, 0, 200));
  data.nodes.push_back(node(data, "follower", 0, NodeKind::group, 300, 0));
  data.nodes.push_back(node(data, "ball", kNone, NodeKind::external_target, 50, 300));
  data.bone_rests.assign(data.nodes.size(), 0.0f);

  auto ik = entry(data, "arm_ik", ConstraintKind::ik_chain, 1);
  ik.flags = kConstraintStretch;
  ik.end_bone = 2;
  ik.end_target = 3;
  ik.params[constraint_param::max_stretch] = 1.5f;
  ik.params[constraint_param::min_compression] = 1;
  data.constraints.push_back(ik);
  auto aim = entry(data, "look", ConstraintKind::aim, 4);
  aim.flags = kConstraintRotation;
  target(data, aim, 6);
  data.constraints.push_back(aim);
  auto keep = entry(data, "leash", ConstraintKind::distance, 5);
  keep.flags = kConstraintPositionX | kConstraintPositionY;
  keep.params[constraint_param::distance] = 50;
  target(data, keep, 3);
  data.constraints.push_back(keep);

  ActionRecord fade{};
  fade.id = data.intern("fade-id");
  fade.name = data.intern("fade");
  fade.frame_rate = 24;
  fade.duration = 10;
  fade.root_motion_node = kNone;
  fade.track_count = 1;
  data.actions.push_back(fade);
  data.tracks.push_back({kConstraintTargetKind, 0, kConstraintChannelStrength, 0, 2});
  data.keys.push_back({0, 0, static_cast<std::uint32_t>(Interpolation::linear), 0, 0, 0, 0});
  data.keys.push_back({10, 1, static_cast<std::uint32_t>(Interpolation::linear), 0, 0, 0, 0});
  return data;
}

double distance(double ax, double ay, double bx, double by) {
  return std::hypot(ax - bx, ay - by);
}

// The tip of a 100-unit Bone without stretch.
void tip(const Affine& m, double& x, double& y) {
  x = m.a * 100.0 + m.tx;
  y = m.b * 100.0 + m.ty;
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
  VR_CHECK(tools::encode_binary(tools::decode_character(character)) == bytes);
  VR_CHECK(tools::write_json(tools::decode_character(character)) == json);
  VR_CHECK(json.find("\"constraints\"") != std::string::npos);
  VR_CHECK(json.find("\"constraint\": \"tag-arm_ik\"") != std::string::npos);
}

void rejects(const CharacterData& data) {
  // A required feature the file does not list.
  auto bytes = tools::encode_binary(data);
  const std::uint64_t none = 0;
  std::memcpy(bytes.data() + 8, &none, sizeof(none));
  Character character;
  const auto missing = Character::load(bytes, character);
  VR_CHECK(missing.error == LoadError::invalid_data && missing.message.find("constraints") != std::string::npos);
  // A target inside its owner.
  auto inside = data;
  inside.constraints[0].end_target = 2;
  VR_CHECK(Character::load(tools::encode_binary(inside), character).error == LoadError::invalid_data);
  // An end Bone that is not below the root.
  auto loose = data;
  loose.constraints[0].end_bone = 3;
  VR_CHECK(Character::load(tools::encode_binary(loose), character).error == LoadError::invalid_data);
  // A Strength key out of range.
  auto strong = data;
  strong.keys[1].value = 2;
  VR_CHECK(Character::load(tools::encode_binary(strong), character).error == LoadError::invalid_data);
}

void poses(const CharacterData& data) {
  const auto bytes = tools::encode_binary(data);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  double x = 0;
  double y = 0;
  // The arm reaches the target.
  tip(pose.world()[2], x, y);
  VR_CHECK_NEAR(distance(x, y, 150, 50), 0, 1e-3);
  // Aim: the aimer's +X points at the ball; Distance: the follower keeps 50 units.
  VR_CHECK_NEAR(std::atan2(pose.world()[4].b, pose.world()[4].a) * kDegrees, std::atan2(100.0, 50.0) * kDegrees, 1e-4);
  VR_CHECK_NEAR(distance(pose.world()[5].tx, pose.world()[5].ty, 150, 50), 50, 1e-3);

  // The game moves the hand target; the arm and the follower follow.
  VR_CHECK(instance.set_target("hand_ik", 60, 120));
  instance.pose(pose);
  tip(pose.world()[2], x, y);
  VR_CHECK_NEAR(distance(x, y, 60, 120), 0, 1e-3);
  VR_CHECK_NEAR(pose.world()[3].tx, 60, 1e-4);
  VR_CHECK_NEAR(distance(pose.world()[5].tx, pose.world()[5].ty, 60, 120), 50, 1e-3);
  // The external target moves the aimer.
  VR_CHECK(instance.set_target("ball", 100, 200));
  instance.pose(pose);
  VR_CHECK_NEAR(std::atan2(pose.world()[4].b, pose.world()[4].a) * kDegrees, 0, 1e-4);
  VR_CHECK(!instance.set_target("nobody", 0, 0));

  // Out of reach: stretch up to 1.5, shared evenly, along the target direction.
  VR_CHECK(instance.set_target("hand_ik", 300, 100));
  instance.pose(pose);
  const double direction = std::atan2(100.0, 300.0) * kDegrees;
  VR_CHECK_NEAR(std::atan2(pose.world()[1].b, pose.world()[1].a) * kDegrees, direction, 1e-4);
  VR_CHECK_NEAR(distance(pose.world()[2].tx, pose.world()[2].ty, 0, 0), 150, 1e-3);

  // A world rotation for the target and clearing it.
  VR_CHECK(instance.set_target_rotation("hand_ik", 45));
  instance.pose(pose);
  VR_CHECK_NEAR(std::atan2(pose.world()[3].b, pose.world()[3].a) * kDegrees, 45, 1e-4);
  VR_CHECK(instance.clear_target("hand_ik"));
  instance.clear_targets();
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[3].tx, 150, 1e-4);

  // The Strength track: off at frame 0 (the Direct pose), half at frame 5.
  VR_CHECK(instance.set_action("fade"));
  instance.set_frame(0);
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[1].a, 1, 1e-9);
  VR_CHECK_NEAR(pose.world()[1].b, 0, 1e-9);
  instance.set_frame(10);
  instance.pose(pose);
  tip(pose.world()[2], x, y);
  VR_CHECK_NEAR(distance(x, y, 150, 50), 0, 1e-3);

  // The mixer (GAME-030) blends the Strength track as the single action does.
  Instance mixed(character);
  VR_CHECK(mixed.mixer().play(0, "fade"));
  mixed.pose(pose);
  VR_CHECK_NEAR(pose.world()[1].a, 1, 1e-9);
  VR_CHECK_NEAR(pose.world()[1].b, 0, 1e-9);
  mixed.mixer().advance(10.0 / 24.0);
  mixed.pose(pose);
  tip(pose.world()[2], x, y);
  VR_CHECK_NEAR(distance(x, y, 150, 50), 0, 1e-3);
}

}  // namespace

int main() {
  const CharacterData data = arm();
  round_trips(data);
  rejects(data);
  poses(data);
  return vecto_runtime::test::finish("constraints");
}
