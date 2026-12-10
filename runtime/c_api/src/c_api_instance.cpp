// GAME-070: instances: simple playback, targets, controls, bone overrides, deformation,
// secondary motion and the transform queries on the last pose.

#include "c_api_internal.hpp"

#include <cmath>

namespace {

using vecto_runtime::BoneChannel;
using vecto_runtime::Character;
using vecto_runtime::Deformation;
using vecto_runtime::kNone;

bool is_finite(double value) noexcept {
  return std::isfinite(value);
}

std::string_view node_name(const vrt_instance& instance, std::uint32_t node) noexcept {
  const Character& core = instance.owner->core;
  return core.string(core.node(node).name);
}

std::string_view control_name(const vrt_instance& instance, std::uint32_t control) noexcept {
  const Character& core = instance.owner->core;
  return core.string(core.control(control).name);
}

struct Frame {
  double a = 1;
  double b = 0;
  double c = 0;
  double d = 1;
  double tx = 0;
  double ty = 0;
};

Frame frame_of(const double values[6]) noexcept {
  return Frame{values[0], values[1], values[2], values[3], values[4], values[5]};
}

Frame multiply(const Frame& p, const Frame& q) noexcept {
  return Frame{p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b, p.a * q.c + p.c * q.d,
               p.b * q.c + p.d * q.d, p.a * q.tx + p.c * q.ty + p.tx, p.b * q.tx + p.d * q.ty + p.ty};
}

Frame inverse(const Frame& f) noexcept {
  const double determinant = f.a * f.d - f.b * f.c;
  if (determinant == 0.0 || !std::isfinite(determinant)) {
    return Frame{};
  }
  const double a = f.d / determinant;
  const double b = -f.b / determinant;
  const double c = -f.c / determinant;
  const double d = f.a / determinant;
  return Frame{a, b, c, d, -(a * f.tx + c * f.ty), -(b * f.tx + d * f.ty)};
}

// The node's joint frame relative to the frame its parent gives it (runtime/spec/format.md
// section 9): the parent's joint frame for a Bone under a Bone, its carried frame otherwise.
Frame local_frame(const vrt_instance& instance, std::uint32_t node, const Frame& joint) noexcept {
  const Character& core = instance.owner->core;
  const vecto_runtime::NodeRecord record = core.node(node);
  if (record.parent == kNone) {
    return joint;
  }
  double parent_carried[6];
  double parent_joint[6];
  instance.core.node_frames(record.parent, parent_carried, parent_joint);
  const auto bone = static_cast<std::uint32_t>(vecto_runtime::NodeKind::bone);
  const bool bone_under_bone = record.kind == bone && core.node(record.parent).kind == bone;
  return multiply(inverse(frame_of(bone_under_bone ? parent_joint : parent_carried)), joint);
}

vrt_transform transform_of(const Frame& f) noexcept {
  return vrt_transform{f.a, f.b, f.c, f.d, f.tx, f.ty};
}

}  // namespace

extern "C" {

vrt_result VRT_CALL vrt_instance_create(const vrt_character* character, vrt_instance** out) {
  constexpr const char* kFunction = "vrt_instance_create";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  vrt_instance* instance = vrt_detail::create<vrt_instance>(*character);
  if (instance == nullptr) {
    return vrt_detail::fail(VRT_ERROR_OUT_OF_MEMORY, kFunction, "the allocator returned NULL");
  }
  // The character outlives its instances: vrt_character_destroy refuses while any exist.
  character->instances.fetch_add(1);
  *out = instance;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_destroy(vrt_instance* instance) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_destroy", "instance is NULL");
  const vrt_character* owner = instance->owner;
  vrt_detail::destroy(instance);
  owner->instances.fetch_sub(1);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_action(vrt_instance* instance, uint32_t action) {
  constexpr const char* kFunction = "vrt_instance_set_action";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  if (action != VRT_NONE) {
    VRT_REQUIRE_INDEX(action, instance->owner->core.action_count(), kFunction, "action");
  }
  instance->core.set_action_index(action);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_action(const vrt_instance* instance, uint32_t* action) {
  VRT_REQUIRE(instance != nullptr && action != nullptr, "vrt_instance_get_action", "instance or action is NULL");
  *action = instance->core.action_index();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_time(vrt_instance* instance, double seconds) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_set_time", "instance is NULL");
  VRT_REQUIRE(is_finite(seconds), "vrt_instance_set_time", "seconds is not finite");
  instance->core.set_time(seconds);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_time(const vrt_instance* instance, double* seconds) {
  VRT_REQUIRE(instance != nullptr && seconds != nullptr, "vrt_instance_get_time", "instance or seconds is NULL");
  const std::uint32_t action = instance->core.action_index();
  *seconds = action == kNone
                 ? 0.0
                 : instance->core.frame() / static_cast<double>(instance->owner->core.action(action).frame_rate);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_frame(vrt_instance* instance, double frame) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_set_frame", "instance is NULL");
  VRT_REQUIRE(is_finite(frame), "vrt_instance_set_frame", "frame is not finite");
  instance->core.set_frame(frame);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_frame(const vrt_instance* instance, double* frame) {
  VRT_REQUIRE(instance != nullptr && frame != nullptr, "vrt_instance_get_frame", "instance or frame is NULL");
  *frame = instance->core.frame();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_speed(vrt_instance* instance, double speed) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_set_speed", "instance is NULL");
  VRT_REQUIRE(is_finite(speed), "vrt_instance_set_speed", "speed is not finite");
  instance->speed = speed;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_speed(const vrt_instance* instance, double* speed) {
  VRT_REQUIRE(instance != nullptr && speed != nullptr, "vrt_instance_get_speed", "instance or speed is NULL");
  *speed = instance->speed;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_advance(vrt_instance* instance, double seconds) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_advance", "instance is NULL");
  VRT_REQUIRE(is_finite(seconds), "vrt_instance_advance", "seconds is not finite");
  const double scaled = seconds * instance->speed;
  if (instance->core.mixer().active()) {
    instance->core.mixer().advance(scaled);
  } else {
    instance->core.advance(scaled);
  }
  instance->core.secondary_motion().advance(seconds);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_target(vrt_instance* instance, uint32_t node, double x, double y) {
  constexpr const char* kFunction = "vrt_instance_set_target";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  VRT_REQUIRE(is_finite(x) && is_finite(y), kFunction, "x or y is not finite");
  (void)instance->core.set_target(node_name(*instance, node), x, y);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_target_rotation(vrt_instance* instance, uint32_t node, double degrees) {
  constexpr const char* kFunction = "vrt_instance_set_target_rotation";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  VRT_REQUIRE(is_finite(degrees), kFunction, "degrees is not finite");
  (void)instance->core.set_target_rotation(node_name(*instance, node), degrees);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_clear_target(vrt_instance* instance, uint32_t node) {
  constexpr const char* kFunction = "vrt_instance_clear_target";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  (void)instance->core.clear_target(node_name(*instance, node));
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_clear_targets(vrt_instance* instance) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_clear_targets", "instance is NULL");
  instance->core.clear_targets();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_control(vrt_instance* instance, uint32_t control, double x) {
  constexpr const char* kFunction = "vrt_instance_set_control";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(control, instance->owner->core.control_count(), kFunction, "control");
  VRT_REQUIRE(is_finite(x), kFunction, "x is not finite");
  (void)instance->core.set_control(control_name(*instance, control), x);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_control_2d(vrt_instance* instance, uint32_t control, double x, double y) {
  constexpr const char* kFunction = "vrt_instance_set_control_2d";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(control, instance->owner->core.control_count(), kFunction, "control");
  VRT_REQUIRE(is_finite(x) && is_finite(y), kFunction, "x or y is not finite");
  (void)instance->core.set_control(control_name(*instance, control), x, y);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_clear_control(vrt_instance* instance, uint32_t control) {
  constexpr const char* kFunction = "vrt_instance_clear_control";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(control, instance->owner->core.control_count(), kFunction, "control");
  (void)instance->core.clear_control(control_name(*instance, control));
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_clear_controls(vrt_instance* instance) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_clear_controls", "instance is NULL");
  instance->core.clear_controls();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_control(const vrt_instance* instance, uint32_t control, double* x, double* y) {
  constexpr const char* kFunction = "vrt_instance_get_control";
  VRT_REQUIRE(instance != nullptr && x != nullptr && y != nullptr, kFunction, "instance, x or y is NULL");
  VRT_REQUIRE_INDEX(control, instance->owner->core.control_count(), kFunction, "control");
  (void)instance->core.control_value(control_name(*instance, control), *x, *y);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_bone_override(vrt_instance* instance, uint32_t node, int32_t channel, double x,
                                                   double y, double weight) {
  constexpr const char* kFunction = "vrt_instance_set_bone_override";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  VRT_REQUIRE(channel >= VRT_BONE_TRANSLATE && channel <= VRT_BONE_SCALE, kFunction, "unknown channel");
  VRT_REQUIRE(instance->core.set_bone_override(node, static_cast<BoneChannel>(channel), x, y, weight), kFunction,
              "an external target, or a value that is not finite");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_clear_bone_override(vrt_instance* instance, uint32_t node, int32_t channel) {
  constexpr const char* kFunction = "vrt_instance_clear_bone_override";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  if (channel == VRT_BONE_ALL) {
    (void)instance->core.clear_bone_override(node);
    return VRT_OK;
  }
  VRT_REQUIRE(channel >= VRT_BONE_TRANSLATE && channel <= VRT_BONE_SCALE, kFunction, "unknown channel");
  (void)instance->core.clear_bone_override(node, static_cast<BoneChannel>(channel));
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_clear_bone_overrides(vrt_instance* instance) {
  VRT_REQUIRE(instance != nullptr, "vrt_instance_clear_bone_overrides", "instance is NULL");
  instance->core.clear_bone_overrides();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_bone_overridden(const vrt_instance* instance, uint32_t node,
                                                     int32_t* overridden) {
  constexpr const char* kFunction = "vrt_instance_get_bone_overridden";
  VRT_REQUIRE(instance != nullptr && overridden != nullptr, kFunction, "instance or overridden is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  *overridden = instance->core.bone_overridden(node) ? 1 : 0;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_set_deformation(vrt_instance* instance, int32_t mode) {
  constexpr const char* kFunction = "vrt_instance_set_deformation";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE(mode >= VRT_DEFORMATION_AUTOMATIC && mode <= VRT_DEFORMATION_SKINNING, kFunction, "unknown mode");
  instance->core.set_deformation(static_cast<Deformation>(mode));
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_deformation(const vrt_instance* instance, int32_t* mode) {
  VRT_REQUIRE(instance != nullptr && mode != nullptr, "vrt_instance_get_deformation", "instance or mode is NULL");
  *mode = static_cast<int32_t>(instance->core.deformation());
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_deformation_in_effect(const vrt_instance* instance, int32_t* mode) {
  VRT_REQUIRE(instance != nullptr && mode != nullptr, "vrt_instance_get_deformation_in_effect",
              "instance or mode is NULL");
  *mode = static_cast<int32_t>(instance->core.deformation_in_effect());
  return VRT_OK;
}

vrt_result VRT_CALL vrt_secondary_set_placement(vrt_instance* instance, const vrt_transform* placement) {
  constexpr const char* kFunction = "vrt_secondary_set_placement";
  VRT_REQUIRE(instance != nullptr && placement != nullptr, kFunction, "instance or placement is NULL");
  const vrt_transform& p = *placement;
  VRT_REQUIRE(is_finite(p.a) && is_finite(p.b) && is_finite(p.c) && is_finite(p.d) && is_finite(p.tx) && is_finite(p.ty), kFunction,
              "a value is not finite");
  instance->core.secondary_motion().set_placement(p.a, p.b, p.c, p.d, p.tx, p.ty);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_secondary_reset(vrt_instance* instance) {
  VRT_REQUIRE(instance != nullptr, "vrt_secondary_reset", "instance is NULL");
  instance->core.secondary_motion().reset();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_secondary_advance(vrt_instance* instance, double seconds) {
  VRT_REQUIRE(instance != nullptr, "vrt_secondary_advance", "instance is NULL");
  VRT_REQUIRE(is_finite(seconds), "vrt_secondary_advance", "seconds is not finite");
  instance->core.secondary_motion().advance(seconds);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_secondary_set(vrt_instance* instance, uint32_t setting, double value) {
  constexpr const char* kFunction = "vrt_secondary_set";
  VRT_REQUIRE(instance != nullptr, kFunction, "instance is NULL");
  VRT_REQUIRE(is_finite(value), kFunction, "value is not finite");
  vecto_runtime::SecondaryMotion& motion = instance->core.secondary_motion();
  switch (setting) {
    case VRT_SECONDARY_PREROLL:
      motion.set_preroll(value);
      return VRT_OK;
    case VRT_SECONDARY_TELEPORT_DISTANCE:
      motion.set_teleport_distance(value);
      return VRT_OK;
    case VRT_SECONDARY_WORLD_GRAVITY:
      motion.set_world_gravity(value != 0.0);
      return VRT_OK;
    default:
      return vrt_detail::fail(VRT_ERROR_INVALID_ARGUMENT, kFunction, "unknown setting");
  }
}

vrt_result VRT_CALL vrt_secondary_get(const vrt_instance* instance, uint32_t setting, double* value) {
  constexpr const char* kFunction = "vrt_secondary_get";
  VRT_REQUIRE(instance != nullptr && value != nullptr, kFunction, "instance or value is NULL");
  const vecto_runtime::SecondaryMotion& motion = instance->core.secondary_motion();
  switch (setting) {
    case VRT_SECONDARY_PREROLL:
      *value = motion.preroll();
      return VRT_OK;
    case VRT_SECONDARY_TELEPORT_DISTANCE:
      *value = motion.teleport_distance();
      return VRT_OK;
    case VRT_SECONDARY_WORLD_GRAVITY:
      *value = motion.world_gravity() ? 1.0 : 0.0;
      return VRT_OK;
    default:
      return vrt_detail::fail(VRT_ERROR_INVALID_ARGUMENT, kFunction, "unknown setting");
  }
}

vrt_result VRT_CALL vrt_secondary_get_active(const vrt_instance* instance, int32_t* active) {
  VRT_REQUIRE(instance != nullptr && active != nullptr, "vrt_secondary_get_active", "instance or active is NULL");
  *active = instance->core.secondary_motion().active() ? 1 : 0;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_node_transform(const vrt_instance* instance, uint32_t node, int32_t space,
                                                    vrt_transform* out) {
  constexpr const char* kFunction = "vrt_instance_get_node_transform";
  VRT_REQUIRE(instance != nullptr && out != nullptr, kFunction, "instance or out is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  VRT_REQUIRE(space == VRT_SPACE_LOCAL || space == VRT_SPACE_CHARACTER, kFunction, "unknown space");
  if (!instance->posed) {
    return vrt_detail::fail(VRT_ERROR_STATE, kFunction, "the instance has not posed yet");
  }
  double carried[6];
  double joint[6];
  instance->core.node_frames(node, carried, joint);
  const Frame frame = frame_of(joint);
  *out = transform_of(space == VRT_SPACE_LOCAL ? local_frame(*instance, node, frame) : frame);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_bone_tip(const vrt_instance* instance, uint32_t node, int32_t space, double* x,
                                              double* y) {
  constexpr const char* kFunction = "vrt_instance_get_bone_tip";
  VRT_REQUIRE(instance != nullptr && x != nullptr && y != nullptr, kFunction, "instance, x or y is NULL");
  VRT_REQUIRE_INDEX(node, instance->owner->core.node_count(), kFunction, "node");
  VRT_REQUIRE(space == VRT_SPACE_LOCAL || space == VRT_SPACE_CHARACTER, kFunction, "unknown space");
  if (!instance->posed) {
    return vrt_detail::fail(VRT_ERROR_STATE, kFunction, "the instance has not posed yet");
  }
  double carried[6];
  double joint[6];
  instance->core.node_frames(node, carried, joint);
  // The carried frame's X axis is the joint's times the stretch.
  const double length = instance->owner->core.node(node).length;
  const double tip_x = carried[0] * length + carried[4];
  const double tip_y = carried[1] * length + carried[5];
  if (space == VRT_SPACE_CHARACTER) {
    *x = tip_x;
    *y = tip_y;
    return VRT_OK;
  }
  // The tip in the parent's frame: local * (joint^-1 * tip).
  const Frame joint_frame = frame_of(joint);
  const Frame local = local_frame(*instance, node, joint_frame);
  const Frame to_joint = inverse(joint_frame);
  const double in_joint_x = to_joint.a * tip_x + to_joint.c * tip_y + to_joint.tx;
  const double in_joint_y = to_joint.b * tip_x + to_joint.d * tip_y + to_joint.ty;
  *x = local.a * in_joint_x + local.c * in_joint_y + local.tx;
  *y = local.b * in_joint_x + local.d * in_joint_y + local.ty;
  return VRT_OK;
}

}  // extern "C"
