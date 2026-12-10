// GAME-022: controls, pose sets and Path Follow (chunk CTRL): round trips, validation, the
// game's controls, each pose blend kind, control and pose tracks through the single action
// and the mixer, a part along a path, and no allocation per pose after warm-up. Conformance
// with Vecto is checked by the samples' references.

#include "check.hpp"
#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/controls_format.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <numbers>
#include <span>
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

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr auto kLinear = static_cast<std::uint32_t>(Interpolation::linear);

// Node indices of the face.
enum : std::uint32_t { kRoot, kJaw, kBrow, kSlider, kBead, kRail, kTail };
// Pose target indices of the face's pose set.
enum : std::uint32_t { kJawY, kBrowScale, kEyeVisible, kTailStretch };

NodeRecord node(CharacterData& data, const char* name, std::uint32_t parent, NodeKind kind, float x, float y) {
  NodeRecord record{};
  record.id = data.intern(std::string("id-") + name);
  record.name = data.intern(name);
  record.parent = parent;
  record.kind = static_cast<std::uint32_t>(kind);
  record.translate_x = x;
  record.translate_y = y;
  record.scale_x = 1;
  record.scale_y = 1;
  record.length = kind == NodeKind::bone ? 40.0f : bone_default::length;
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

PoseRecord pose(CharacterData& data, const char* name, std::uint32_t control = kNone, std::uint32_t axis = 0) {
  PoseRecord record{};
  record.id = data.intern(std::string("pose-") + name);
  record.name = data.intern(name);
  record.first_value = static_cast<std::uint32_t>(data.pose_values.size());
  record.control = control;
  if (control != kNone) {
    record.axis = axis;
    record.input_min = axis == 0 ? 0.0f : -1.0f;
    record.input_max = 1;
    record.curve_start = 0;
    record.curve_end = 1;
    record.output_min = 0;
    record.output_max = 1;
  }
  return record;
}

void value(CharacterData& data, PoseRecord& record, std::uint32_t target, float stored) {
  data.pose_values.push_back({target, stored});
  ++record.value_count;
}

void track(CharacterData& data, std::uint32_t kind, std::uint32_t target, std::uint32_t channel, float from, float to) {
  const auto first = static_cast<std::uint32_t>(data.keys.size());
  data.tracks.push_back({kind, target, channel, first, 2});
  data.keys.push_back({0, from, kLinear, 0, 0, 0, 0});
  data.keys.push_back({10, to, kLinear, 0, 0, 0, 0});
}

ActionRecord action(CharacterData& data, const char* name, std::uint32_t tracks) {
  ActionRecord record{};
  record.id = data.intern(std::string("action-") + name);
  record.name = data.intern(name);
  record.frame_rate = 24;
  record.duration = 10;
  record.root_motion_node = kNone;
  record.first_track = static_cast<std::uint32_t>(data.tracks.size()) - tracks;
  record.track_count = tracks;
  return record;
}

// root > jaw, brow (with the eye's cutout), slider, bead, rail, tail (a Bone). The pose set
// "face" moves the jaw (add), scales the brow and stretches the tail (multiply) and hides the
// eye (step). "open" is keyed, "blink" follows the slider control, "raise" the region control's
// Y. The bead follows the rail path (Path Follow, aligned, 10 units off the path).
CharacterData face() {
  CharacterData data;
  data.info.name = data.intern("face");
  data.info.exporter = data.intern("control_tests");
  data.info.exporter_version = data.intern("1");
  data.info.source_hash = data.intern("0");
  data.info.frame_rate = 24;
  data.nodes.push_back(node(data, "root", kNone, NodeKind::group, 0, 0));
  data.nodes.push_back(node(data, "jaw", kRoot, NodeKind::group, 0, 50));
  data.nodes.push_back(node(data, "brow", kRoot, NodeKind::group, 0, -30));
  data.nodes.push_back(node(data, "slider", kRoot, NodeKind::group, 200, 0));
  data.nodes.push_back(node(data, "bead", kRoot, NodeKind::group, 0, 0));
  data.nodes.push_back(node(data, "rail", kRoot, NodeKind::group, 100, 0));
  data.nodes.push_back(node(data, "tail", kRoot, NodeKind::bone, 0, 80));
  data.bone_rests.assign(data.nodes.size(), 0.0f);

  data.pages.push_back({data.intern("face.png"), 16, 16, 1, 0});
  data.regions.push_back({data.intern("region-eye"), data.intern("eye"), 0, 0, 0, 8, 8, 0, 0, 0, 8, 8, 4, 4});
  data.attachments.push_back({data.intern("attachment-eye"), data.intern("eye_art"),
                              static_cast<std::uint32_t>(AttachmentKind::region), 0});
  data.region_attachments.push_back({0, 0, 0, 0, 1, 1, 1, 1, 1, 1});
  data.slots.push_back({data.intern("slot-eye"), data.intern("eye"), kBrow, 0, 1, 1, 1, 1, 0});

  data.controls.push_back({data.intern("control-blink"), data.intern("blink"), kSlider,
                           static_cast<std::uint32_t>(ControlKind::slider), 0, 0, 0, 1, 0, 1, 0, 0, 0});
  data.controls.push_back({data.intern("control-look"), data.intern("look"), kNone,
                           static_cast<std::uint32_t>(ControlKind::region), 0, -1, -1, 1, -1, 1, 0, -1, 0});

  const auto add = static_cast<std::uint32_t>(PoseBlend::add);
  const auto multiply = static_cast<std::uint32_t>(PoseBlend::multiply);
  const auto step = static_cast<std::uint32_t>(PoseBlend::step);
  const auto node_kind = static_cast<std::uint32_t>(TargetKind::node);
  data.pose_targets.push_back({node_kind, kJaw, static_cast<std::uint32_t>(Channel::translate_y), add, 50});
  data.pose_targets.push_back({node_kind, kBrow, static_cast<std::uint32_t>(Channel::scale_y), multiply, 1});
  data.pose_targets.push_back({static_cast<std::uint32_t>(TargetKind::slot), 0,
                               static_cast<std::uint32_t>(Channel::visible), step, 1});
  data.pose_targets.push_back({node_kind, kTail, static_cast<std::uint32_t>(Channel::stretch), multiply, 1});
  auto open = pose(data, "open");
  value(data, open, kJawY, 80);
  value(data, open, kTailStretch, 1.5f);
  data.poses.push_back(open);
  auto blink = pose(data, "blink", 0);
  value(data, blink, kBrowScale, 0.2f);
  value(data, blink, kEyeVisible, 0);
  data.poses.push_back(blink);
  auto raise = pose(data, "raise", 1, 1);
  value(data, raise, kBrowScale, 1.5f);
  value(data, raise, kJawY, 45);
  data.poses.push_back(raise);
  data.pose_sets.push_back({data.intern("set-face"), data.intern("face"), 1, 0, 3, 0, 4});

  // The rail: (0, 0) to (100, 0) to (100, 100) in the rail node's frame.
  data.paths.push_back({kRail, 0, 0, 3});
  data.path_points.push_back({0, 0, 0, 1, 0});
  data.path_points.push_back({100, 0, 0.5f, 1, 0});
  data.path_points.push_back({100, 100, 1, 0, 1});
  data.attachments.push_back({data.intern("attachment-rail"), data.intern("rail_path"),
                              static_cast<std::uint32_t>(AttachmentKind::path), 0});
  ConstraintRecord follow{};
  follow.id = data.intern("tag-follow");
  follow.name = data.intern("follow");
  follow.kind = kConstraintKindPathFollow;
  follow.owner = kBead;
  follow.flags = kConstraintPositionX | kConstraintPositionY | kConstraintRotation;
  follow.strength = 1;
  follow.target_count = 1;
  follow.end_bone = kNone;
  follow.end_target = kNone;
  follow.bend_target = kNone;
  follow.params[path_follow_param::progress] = 0.25f;
  follow.params[path_follow_param::align] = 1;
  data.constraints.push_back(follow);
  data.constraint_targets.push_back({kRail, 1, 0, 10, 0, 1, 1});
  data.path_follows.push_back({0, 1});

  // "talk": open's weight and the blink control from 0 to 1; "slide": the bead along the rail.
  track(data, kPoseTargetKind, 0, kPoseChannelWeight, 0, 1);
  track(data, kControlTargetKind, 0, kControlChannelValueX, 0, 1);
  data.actions.push_back(action(data, "talk", 2));
  track(data, kConstraintTargetKind, 0, kConstraintChannelProgress, 0, 1);
  data.actions.push_back(action(data, "slide", 1));
  return data;
}

bool eye_drawn(const Pose& pose) {
  return !pose.draws().empty();
}

void round_trips(const CharacterData& data) {
  const std::string json = tools::write_json(data);
  CharacterData read;
  std::string error;
  VR_CHECK(tools::read_json(json, read, error));
  VR_CHECK(error.empty());
  VR_CHECK(tools::write_json(read) == json);
  const auto bytes = tools::encode_binary(data);
  Character character;
  const auto status = Character::load(bytes, character);
  VR_CHECK(status.ok());
  if (!status.ok()) {
    std::fprintf(stderr, "load: %s\n", status.message.c_str());
  }
  VR_CHECK(tools::encode_binary(tools::decode_character(character)) == bytes);
  VR_CHECK(tools::write_json(tools::decode_character(character)) == json);
  VR_CHECK((character.required_features() & feature::controls) != 0);
  VR_CHECK(json.find("\"controls\"") != std::string::npos);
  VR_CHECK(json.find("\"kind\": \"path\"") != std::string::npos);
  VR_CHECK(json.find("\"control\": \"control-blink\"") != std::string::npos);
  VR_CHECK(json.find("\"pose\": \"pose-open\"") != std::string::npos);
  VR_CHECK(json.find("\"channel\": \"progress\"") != std::string::npos);
  VR_CHECK(json.find("\"kind\": \"path_follow\"") != std::string::npos);
}

void rejects(const CharacterData& data) {
  Character character;
  // A required feature the file does not list.
  auto bytes = tools::encode_binary(data);
  const std::uint64_t only_constraints = feature::region_attachments | feature::constraints;
  std::memcpy(bytes.data() + 8, &only_constraints, sizeof(only_constraints));
  const auto missing = Character::load(bytes, character);
  VR_CHECK(missing.error == LoadError::invalid_data && missing.message.find("controls") != std::string::npos);
  // Scale adds instead of multiplying.
  auto blend = data;
  blend.pose_targets[kBrowScale].blend = static_cast<std::uint32_t>(PoseBlend::add);
  VR_CHECK(Character::load(tools::encode_binary(blend), character).error == LoadError::invalid_data);
  // Path lengths that do not increase.
  auto lengths = data;
  lengths.path_points[1].length = 0;
  VR_CHECK(Character::load(tools::encode_binary(lengths), character).error == LoadError::invalid_data);
  // A Path Follow target without its path.
  auto unbound = data;
  unbound.path_follows.clear();
  VR_CHECK(Character::load(tools::encode_binary(unbound), character).error == LoadError::invalid_data);
  // A pose weight key out of range.
  auto heavy = data;
  heavy.keys[1].value = 2;
  VR_CHECK(Character::load(tools::encode_binary(heavy), character).error == LoadError::invalid_data);
}

void controls_and_poses(const Character& character) {
  Instance instance(character);
  Pose pose;
  // Rest: no pose has weight.
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 50, 1e-5);
  VR_CHECK_NEAR(pose.world()[kBrow].d, 1, 1e-9);
  VR_CHECK(eye_drawn(pose));
  double x = 0;
  double y = 0;
  VR_CHECK(instance.control_value("blink", x, y) && x == 0);
  VR_CHECK(!instance.set_control("wink", 1));
  VR_CHECK(!instance.control_value("wink", x, y));

  // The game blinks: weight 0.8 by the slider, Neutral keeps 0.2. Multiply: 0.2^0.8; step: the
  // blink outweighs Neutral and hides the eye; the jaw has no active pose.
  VR_CHECK(instance.set_control("blink", 0.8));
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kBrow].d, std::pow(0.2, 0.8), 1e-6);
  VR_CHECK(!eye_drawn(pose));
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 50, 1e-5);

  // A tie with Neutral goes to the pose.
  VR_CHECK(instance.set_control("blink", 0.5));
  instance.pose(pose);
  VR_CHECK(!eye_drawn(pose));
  VR_CHECK(instance.set_control("blink", 0.49));
  instance.pose(pose);
  VR_CHECK(eye_drawn(pose));

  // Clamped to the control's range.
  VR_CHECK(instance.set_control("blink", 7));
  VR_CHECK(instance.control_value("blink", x, y) && x == 1);

  // Blink 0.3 and raise 1 (look's Y at the top): weights normalize by 1.3. The jaw adds raise's
  // share of -5; the brow multiplies both factors; the eye follows raise, which leaves it at
  // Neutral, so it stays drawn.
  VR_CHECK(instance.set_control("blink", 0.3));
  VR_CHECK(instance.set_control("look", 0.5, 1));
  VR_CHECK(instance.control_value("look", x, y) && x == 0.5 && y == 1);
  instance.pose(pose);
  const double blink = 0.3 / 1.3;
  const double raise = 1.0 / 1.3;
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 50 + raise * (45 - 50), 1e-5);
  VR_CHECK_NEAR(pose.world()[kBrow].d, std::pow(0.2, blink) * std::pow(1.5, raise), 1e-6);
  VR_CHECK(eye_drawn(pose));
  // set_control(name, x) keeps a region's Y.
  VR_CHECK(instance.set_control("look", -0.5));
  VR_CHECK(instance.control_value("look", x, y) && x == -0.5 && y == 1);

  // The action keys open's weight and the blink control; the game's value replaces the
  // keyed one until cleared.
  instance.clear_controls();
  VR_CHECK(instance.set_action("talk"));
  instance.set_frame(10);
  instance.pose(pose);
  // open 1 and blink 1: half each. The tail stretches by 1.5^0.5; open wins the eye's tie
  // with blink (the earlier pose) and leaves it drawn.
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 65, 1e-5);
  VR_CHECK_NEAR(pose.world()[kBrow].d, std::sqrt(0.2), 1e-6);
  VR_CHECK(eye_drawn(pose));
  VR_CHECK(instance.set_control("blink", 0));
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 80, 1e-5);
  VR_CHECK_NEAR(pose.world()[kBrow].d, 1, 1e-9);
  VR_CHECK(instance.clear_control("blink"));
  instance.set_frame(5);
  instance.pose(pose);
  // open 0.5, blink 0.5: total 1, no normalization.
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 65, 1e-5);
  VR_CHECK_NEAR(pose.world()[kBrow].d, std::sqrt(0.2), 1e-6);
  VR_CHECK(instance.control_value("blink", x, y) && std::abs(x - 0.5) < 1e-9);

  // The mixer plays the same tracks: a keyed control and a keyed weight are not ignored.
  Instance mixed(character);
  VR_CHECK(mixed.mixer().play(0, "talk"));
  mixed.pose(pose);
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 50, 1e-5);
  mixed.mixer().advance(10.0 / 24.0);
  mixed.pose(pose);
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 65, 1e-5);
  VR_CHECK_NEAR(pose.world()[kBrow].d, std::sqrt(0.2), 1e-6);

  // Driven mode (an AnimationPlayer sets the time): the keyed control follows it, and a value
  // the game set keeps overriding it.
  Instance driven(character);
  const DrivenLayer layer{character.find_action("talk"), 10.0 / 24.0, 1.0, false};
  driven.mixer().set_driven(std::span<const DrivenLayer>(&layer, 1));
  driven.pose(pose);
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 65, 1e-5);
  VR_CHECK(driven.control_value("blink", x, y) && std::abs(x - 1) < 1e-9);
  VR_CHECK(driven.set_control("blink", 0));
  driven.pose(pose);
  VR_CHECK_NEAR(pose.world()[kJaw].ty, 80, 1e-5);
}

void path_follow(const Character& character) {
  Instance instance(character);
  Pose pose;
  // Progress 0.25 at rest: (50, 0) on the rail, which sits at (100, 0); aligned, 10 units off.
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kBead].tx, 150, 1e-4);
  VR_CHECK_NEAR(pose.world()[kBead].ty, 10, 1e-4);
  VR_CHECK_NEAR(std::atan2(pose.world()[kBead].b, pose.world()[kBead].a) * kDegrees, 0, 1e-4);
  // The progress track: five positions along the rail.
  VR_CHECK(instance.set_action("slide"));
  const double frames[] = {0, 2.5, 5, 7.5, 10};
  const double xs[] = {100, 150, 200, 200 - 10 * std::sqrt(0.5), 190};
  const double ys[] = {10, 10, 10, 50 + 10 * std::sqrt(0.5), 100};
  const double turns[] = {0, 0, 0, 45, 90};
  for (int index = 0; index < 5; ++index) {
    instance.set_frame(frames[index]);
    instance.pose(pose);
    VR_CHECK_NEAR(pose.world()[kBead].tx, xs[index], 1e-4);
    VR_CHECK_NEAR(pose.world()[kBead].ty, ys[index], 1e-4);
    VR_CHECK_NEAR(std::atan2(pose.world()[kBead].b, pose.world()[kBead].a) * kDegrees, turns[index], 1e-4);
  }
  // Through the mixer.
  Instance mixed(character);
  VR_CHECK(mixed.mixer().play(0, "slide"));
  mixed.mixer().advance(10.0 / 24.0);
  mixed.pose(pose);
  VR_CHECK_NEAR(pose.world()[kBead].tx, 190, 1e-4);
  VR_CHECK_NEAR(pose.world()[kBead].ty, 100, 1e-4);
}

void closed_path(CharacterData data) {
  data.paths[0].closed = 1;
  data.constraints[0].params[path_follow_param::progress] = 1.25f;
  const auto bytes = tools::encode_binary(data);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  // A closed path wraps: 1.25 is 0.25.
  VR_CHECK_NEAR(pose.world()[kBead].tx, 150, 1e-4);
  VR_CHECK_NEAR(pose.world()[kBead].ty, 10, 1e-4);
}

void no_allocation(const Character& character) {
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.set_action("talk"));
  instance.pose(pose);
  const std::size_t before = allocations;
  for (int index = 0; index < 1000; ++index) {
    instance.set_frame(index % 11);
    (void)instance.set_control("blink", (index % 7) / 6.0);
    (void)instance.set_control("look", 0, (index % 5) / 2.0 - 1);
    instance.pose(pose);
  }
  VR_CHECK(instance.set_action("slide"));
  for (int index = 0; index < 100; ++index) {
    instance.set_frame(index % 11);
    instance.pose(pose);
  }
  VR_CHECK(allocations == before);
}

}  // namespace

int main() {
  const CharacterData data = face();
  round_trips(data);
  rejects(data);
  const auto bytes = tools::encode_binary(data);
  Character character;
  const auto status = Character::load(bytes, character);
  VR_CHECK(status.ok());
  if (status.ok()) {
    controls_and_poses(character);
    path_follow(character);
    no_allocation(character);
  }
  closed_path(data);
  return vecto_runtime::test::finish("controls");
}
