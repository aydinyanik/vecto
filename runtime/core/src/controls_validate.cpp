// GAME-022: validation of chunk CTRL (controls, pose sets, path attachments and Path Follow
// targets), of Path Follow entries in CNST and of control and pose tracks
// (runtime/spec/format.md, section "Controls, poses and paths").

#include "controls_validate.hpp"

#include "vecto_runtime/controls_format.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime {

namespace {

class ControlValidator final {
 public:
  ControlValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    const bool used = character_.control_count() > 0 || character_.pose_set_count() > 0 ||
                      character_.path_count() > 0 || path_follow_entries() > 0;
    if (used && (character_.required_features() & feature::controls) == 0) {
      return fail("the file holds controls, poses or paths but does not list feature controls in required_features");
    }
    return controls() && pose_sets() && paths() && path_follows() && tracks();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  std::string label(const char* kind, std::uint32_t index, std::uint32_t name) const {
    std::string where = std::string(kind) + " " + std::to_string(index);
    if (name < character_.string_count()) {
      where += " '" + std::string(character_.string(name)) + "'";
    }
    return where;
  }

  bool named(const std::string& where, std::uint32_t id, std::uint32_t name) {
    if (id >= character_.string_count() || character_.string(id).empty() || name >= character_.string_count() ||
        character_.string(name).empty()) {
      return fail(where + ": id and name must be non-empty strings");
    }
    return true;
  }

  bool unique(const char* kind, std::vector<std::string_view> values, const char* field) {
    std::sort(values.begin(), values.end());
    if (std::adjacent_find(values.begin(), values.end()) != values.end()) {
      return fail(std::string("two ") + kind + "s share a" + (field[0] == 'i' ? "n " : " ") + field);
    }
    return true;
  }

  std::uint32_t path_follow_entries() const noexcept {
    std::uint32_t count = 0;
    for (std::uint32_t index = 0; index < character_.constraint_count(); ++index) {
      count += character_.constraint(index).kind == kConstraintKindPathFollow ? 1 : 0;
    }
    return count;
  }

  bool controls() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    for (std::uint32_t index = 0; index < character_.control_count(); ++index) {
      const ControlRecord control = character_.control(index);
      const std::string where = label("control", index, control.name);
      if (!named(where, control.id, control.name)) {
        return false;
      }
      if (control.node != kNone && control.node >= character_.node_count()) {
        return fail(where + ": node is not a valid node index or none");
      }
      if (control.kind > static_cast<std::uint32_t>(ControlKind::region)) {
        return fail(where + ": kind is not a known value");
      }
      const float values[] = {control.value_x,   control.value_y,   control.minimum_x,
                              control.maximum_x, control.minimum_y, control.maximum_y,
                              control.neutral_x, control.neutral_y, control.step};
      for (const float value : values) {
        if (!std::isfinite(value)) {
          return fail(where + ": values, ranges, neutral and step must be finite");
        }
      }
      if (control.step < 0) {
        return fail(where + ": step must not be negative");
      }
      ids.push_back(character_.string(control.id));
      names.push_back(character_.string(control.name));
    }
    return unique("control", ids, "id") && unique("control", names, "name");
  }

  bool pose_target(const std::string& where, const PoseTargetRecord& target) {
    if (target.target_kind == static_cast<std::uint32_t>(TargetKind::node)) {
      if (target.target >= character_.node_count() || target.channel > static_cast<std::uint32_t>(Channel::stretch)) {
        return fail(where + ": a node target names a node and a channel from translate_x to stretch");
      }
      const bool bone = character_.node(target.target).kind == static_cast<std::uint32_t>(NodeKind::bone);
      if (target.channel == static_cast<std::uint32_t>(Channel::stretch) && !bone) {
        return fail(where + ": a stretch target needs a bone");
      }
      const bool factor = target.channel >= static_cast<std::uint32_t>(Channel::scale_x);
      const auto blend = static_cast<std::uint32_t>(factor ? PoseBlend::multiply : PoseBlend::add);
      if (target.blend != blend) {
        return fail(where + ": translate and rotate targets add, scale and stretch targets multiply");
      }
    } else if (target.target_kind == static_cast<std::uint32_t>(TargetKind::slot)) {
      if (target.target >= character_.slot_count() || target.channel != static_cast<std::uint32_t>(Channel::visible) ||
          target.blend != static_cast<std::uint32_t>(PoseBlend::step)) {
        return fail(where + ": a slot target names a slot, the visible channel and step blending");
      }
    } else {
      return fail(where + ": target_kind must be node or slot");
    }
    if (!std::isfinite(target.neutral)) {
      return fail(where + ": neutral must be finite");
    }
    if (target.blend == static_cast<std::uint32_t>(PoseBlend::step) && target.neutral != 0.0f &&
        target.neutral != 1.0f) {
      return fail(where + ": a visible target's neutral is 0 or 1");
    }
    return true;
  }

  bool pose(const std::string& where, const PoseRecord& pose, const PoseSetRecord& set, std::uint32_t& next_value) {
    if (!named(where, pose.id, pose.name)) {
      return false;
    }
    if (!(pose.weight >= 0 && pose.weight <= 1)) {
      return fail(where + ": weight must lie in [0, 1]");
    }
    if (pose.first_value != next_value ||
        static_cast<std::uint64_t>(pose.first_value) + pose.value_count > character_.pose_value_count()) {
      return fail(where + ": values must be the next unused value records");
    }
    next_value += pose.value_count;
    const float mapping[] = {pose.input_min, pose.input_max, pose.curve_start,
                             pose.curve_end, pose.output_min, pose.output_max};
    if (pose.control == kNone) {
      for (const float value : mapping) {
        if (std::bit_cast<std::uint32_t>(value) != 0) {
          return fail(where + ": a pose without a control stores 0 in its mapping fields");
        }
      }
      if (pose.axis != 0 || pose.mode != 0) {
        return fail(where + ": a pose without a control stores 0 in axis and mode");
      }
    } else {
      if (pose.control >= character_.control_count() || pose.axis > 1 ||
          pose.mode > static_cast<std::uint32_t>(PoseDriveMode::multiply)) {
        return fail(where + ": control, axis or mode is not valid");
      }
      for (const float value : mapping) {
        if (!std::isfinite(value)) {
          return fail(where + ": the control mapping must be finite");
        }
      }
      if (pose.input_min == pose.input_max) {
        return fail(where + ": the control's input range must have nonzero length");
      }
    }
    for (std::uint32_t index = 0; index < pose.value_count; ++index) {
      const PoseValueRecord value = character_.pose_value(pose.first_value + index);
      if (value.target < set.first_target || value.target - set.first_target >= set.target_count) {
        return fail(where + ": a value names a target outside its pose set");
      }
      for (std::uint32_t other = 0; other < index; ++other) {
        if (character_.pose_value(pose.first_value + other).target == value.target) {
          return fail(where + ": two values name the same target");
        }
      }
      const PoseTargetRecord target = character_.pose_target(value.target);
      if (!std::isfinite(value.value) ||
          (target.blend == static_cast<std::uint32_t>(PoseBlend::step) && value.value != 0.0f &&
           value.value != 1.0f)) {
        return fail(where + ": values must be finite; visible values are 0 or 1");
      }
    }
    return true;
  }

  bool pose_sets() {
    std::vector<std::string_view> ids;
    std::uint32_t next_pose = 0;
    std::uint32_t next_target = 0;
    std::uint32_t next_value = 0;
    for (std::uint32_t index = 0; index < character_.pose_set_count(); ++index) {
      const PoseSetRecord set = character_.pose_set(index);
      const std::string where = label("pose set", index, set.name);
      if (!named(where, set.id, set.name)) {
        return false;
      }
      if (!(set.strength >= 0 && set.strength <= 1)) {
        return fail(where + ": strength must lie in [0, 1]");
      }
      if (set.first_pose != next_pose || set.pose_count == 0 ||
          static_cast<std::uint64_t>(set.first_pose) + set.pose_count > character_.pose_count()) {
        return fail(where + ": poses must be the next one or more unused pose records");
      }
      if (set.first_target != next_target ||
          static_cast<std::uint64_t>(set.first_target) + set.target_count > character_.pose_target_count()) {
        return fail(where + ": targets must be the next unused target records");
      }
      next_pose += set.pose_count;
      next_target += set.target_count;
      ids.push_back(character_.string(set.id));
      for (std::uint32_t target = 0; target < set.target_count; ++target) {
        const PoseTargetRecord record = character_.pose_target(set.first_target + target);
        const std::string at = where + " target " + std::to_string(target);
        if (!pose_target(at, record)) {
          return false;
        }
        for (std::uint32_t other = 0; other < target; ++other) {
          const PoseTargetRecord earlier = character_.pose_target(set.first_target + other);
          if (earlier.target_kind == record.target_kind && earlier.target == record.target &&
              earlier.channel == record.channel) {
            return fail(at + ": two targets of a pose set name the same channel");
          }
        }
      }
      for (std::uint32_t pose_index = set.first_pose; pose_index < set.first_pose + set.pose_count; ++pose_index) {
        const PoseRecord record = character_.pose(pose_index);
        if (!pose(label("pose", pose_index, record.name), record, set, next_value)) {
          return false;
        }
        ids.push_back(character_.string(record.id));
      }
    }
    if (next_pose != character_.pose_count() || next_target != character_.pose_target_count() ||
        next_value != character_.pose_value_count()) {
      return fail("CTRL holds poses, pose targets or pose values that no pose set uses");
    }
    return unique("pose set or pose", ids, "id");
  }

  bool paths() {
    std::uint32_t next_path = 0;
    for (std::uint32_t index = 0; index < character_.attachment_count(); ++index) {
      const AttachmentRecord attachment = character_.attachment(index);
      if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::path)) {
        continue;
      }
      const std::string where = label("attachment", index, attachment.name);
      if (attachment.data != next_path || next_path >= character_.path_count()) {
        return fail(where + ": data must be the next unused path record");
      }
      ++next_path;
    }
    if (next_path != character_.path_count()) {
      return fail("CTRL holds path records that no attachment uses");
    }
    std::uint32_t next_point = 0;
    for (std::uint32_t index = 0; index < character_.path_count(); ++index) {
      const PathRecord path = character_.path(index);
      const std::string where = "path " + std::to_string(index);
      if (path.node >= character_.node_count() || path.closed > 1) {
        return fail(where + ": node must be a valid node index and closed 0 or 1");
      }
      if (path.first_point != next_point || path.point_count < 2 ||
          static_cast<std::uint64_t>(path.first_point) + path.point_count > character_.path_point_count()) {
        return fail(where + ": points must be the next two or more unused point records");
      }
      next_point += path.point_count;
      float previous = 0;
      for (std::uint32_t point = 0; point < path.point_count; ++point) {
        const PathPointRecord record = character_.path_point(path.first_point + point);
        const std::string at = where + " point " + std::to_string(point);
        if (!std::isfinite(record.x) || !std::isfinite(record.y) || !std::isfinite(record.tangent_x) ||
            !std::isfinite(record.tangent_y) || (record.tangent_x == 0 && record.tangent_y == 0)) {
          return fail(at + ": position and tangent must be finite, the tangent not zero");
        }
        const bool first = point == 0;
        const bool last = point + 1 == path.point_count;
        if ((first && record.length != 0.0f) || (last && record.length != 1.0f) ||
            (!first && !(record.length > previous))) {
          return fail(at + ": lengths increase strictly from 0 at the first point to 1 at the last");
        }
        previous = record.length;
      }
    }
    if (next_point != character_.path_point_count()) {
      return fail("CTRL holds path points that no path uses");
    }
    return true;
  }

  bool path_follow_entry(const std::string& where, const ConstraintRecord& record) {
    const float* p = record.params;
    const auto flag = [](float value) { return value == 0.0f || value == 1.0f; };
    if (!flag(p[path_follow_param::align]) || !flag(p[path_follow_param::follow_stretch])) {
      return fail(where + ": align and follow_stretch are 0 or 1");
    }
    for (std::uint32_t index = path_follow_param::follow_stretch + 1; index < kConstraintParamCount; ++index) {
      if (p[index] != 0) {
        return fail(where + ": unused params must be 0");
      }
    }
    const std::uint32_t allowed = kConstraintPositionX | kConstraintPositionY | kConstraintRotation;
    if ((record.flags & ~allowed) != 0) {
      return fail(where + ": a Path Follow entry writes position and rotation only");
    }
    return true;
  }

  bool path_follows() {
    std::uint32_t next = 0;
    for (std::uint32_t index = 0; index < character_.constraint_count(); ++index) {
      const ConstraintRecord record = character_.constraint(index);
      if (record.kind != kConstraintKindPathFollow) {
        continue;
      }
      const std::string where = label("constraint", index, record.name);
      if (!path_follow_entry(where, record)) {
        return false;
      }
      // Every target of the entry has its path, in target order.
      for (std::uint32_t target = 0; target < record.target_count; ++target, ++next) {
        if (next >= character_.path_follow_count() ||
            character_.path_follow(next).constraint_target != record.first_target + target) {
          return fail(where + ": every target needs one path follow record, in target order");
        }
        const std::uint32_t attachment = character_.path_follow(next).attachment;
        if (attachment >= character_.attachment_count() ||
            character_.attachment(attachment).kind != static_cast<std::uint32_t>(AttachmentKind::path)) {
          return fail(where + ": a target's path follow record names no path attachment");
        }
        const PathRecord path = character_.path(character_.attachment(attachment).data);
        if (path.node != character_.constraint_target(record.first_target + target).node) {
          return fail(where + ": a target's node is the node its path lies in");
        }
      }
    }
    if (next != character_.path_follow_count()) {
      return fail("CTRL holds path follow records that no Path Follow target uses");
    }
    return true;
  }

  // Pose weight keys lie in [0, 1]; control values may hold any finite number.
  bool tracks() {
    for (std::uint32_t index = 0; index < character_.track_count(); ++index) {
      const TrackRecord track = character_.track(index);
      if (track.target_kind != kPoseTargetKind) {
        continue;
      }
      for (std::uint32_t key = 0; key < track.key_count; ++key) {
        const float value = character_.key(track.first_key + key).value;
        if (!(value >= 0 && value <= 1)) {
          return fail("track " + std::to_string(index) + ": pose weight keys must lie in [0, 1]");
        }
      }
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
};

}  // namespace

bool valid_control_track(const Character& character, const TrackRecord& track) noexcept {
  if (track.target_kind == kControlTargetKind) {
    return track.target < character.control_count() &&
           (track.channel == kControlChannelValueX || track.channel == kControlChannelValueY);
  }
  return track.target_kind == kPoseTargetKind && track.target < character.pose_count() &&
         track.channel == kPoseChannelWeight;
}

bool validate_controls(const Character& character, LoadStatus& status) {
  return ControlValidator(character, status).run();
}

}  // namespace vecto_runtime
