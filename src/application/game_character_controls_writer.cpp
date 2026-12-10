// GAME-022: writes a Game Character's controls, pose sets, Path Follow paths and their tracks
// into the exporter's JSON (include/vecto/application/game_character_controls.hpp): chunk CTRL,
// path attachments and control, pose and progress tracks after each Action's own tracks.
#include "vecto/application/game_character_controls.hpp"

#include "vecto/application/game_character_export.hpp"
#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/controls_format.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace vecto::application {
namespace {
namespace runtime = vecto_runtime;
using runtime::tools::CharacterData;

template <class Record>
std::unordered_map<std::string, std::uint32_t> ids_of(const CharacterData& data, const std::vector<Record>& records) {
  std::unordered_map<std::string, std::uint32_t> ids;
  for (std::uint32_t index = 0; index < records.size(); ++index) ids.emplace(std::string(data.text(records[index].id)), index);
  return ids;
}

std::optional<std::uint32_t> find(const std::unordered_map<std::string, std::uint32_t>& ids, const std::string& id) {
  const auto found = ids.find(id);
  return found == ids.end() ? std::nullopt : std::optional{found->second};
}

float f32(double value) { return static_cast<float>(value); }

}  // namespace

std::string add_game_character_controls(const GameCharacterPlan& plan, std::string json) {
  const auto& controls = plan.controls;
  const bool tracks = std::ranges::any_of(controls.tracks, [](const auto& entry) { return !entry.second.empty(); });
  if (controls.controls.empty() && controls.pose_sets.empty() && controls.paths.empty() && !tracks) return json;
  CharacterData data;
  std::string error;
  if (!runtime::tools::read_json(json, data, error)) throw std::runtime_error("The character JSON cannot be read: " + error);
  const auto nodes = ids_of(data, data.nodes);
  const auto slots = ids_of(data, data.slots);
  const auto constraints = ids_of(data, data.constraints);

  // Controls.
  std::unordered_map<std::size_t, std::uint32_t> control_of;  // plan control -> record
  std::unordered_map<std::string, std::uint32_t> control_ids;
  for (std::size_t index = 0; index < controls.controls.size(); ++index) {
    const auto& control = controls.controls[index];
    runtime::ControlRecord record{};
    record.id = data.intern(control.id);
    record.name = data.intern(control.name);
    record.node = find(nodes, control.node_id).value_or(runtime::kNone);
    record.kind = static_cast<std::uint32_t>(control.region ? runtime::ControlKind::region : runtime::ControlKind::slider);
    record.value_x = f32(control.value[0]);
    record.value_y = f32(control.value[1]);
    record.minimum_x = f32(control.minimum[0]);
    record.maximum_x = f32(control.maximum[0]);
    record.minimum_y = f32(control.minimum[1]);
    record.maximum_y = f32(control.maximum[1]);
    record.neutral_x = f32(control.neutral[0]);
    record.neutral_y = f32(control.neutral[1]);
    record.step = f32(std::max(0.0, control.step));
    control_of[index] = static_cast<std::uint32_t>(data.controls.size());
    control_ids[control.id] = static_cast<std::uint32_t>(data.controls.size());
    data.controls.push_back(record);
  }

  // Pose sets: targets that did not reach the file (a part left out) are dropped with their values.
  std::unordered_map<std::string, std::uint32_t> pose_ids;
  for (const auto& set : controls.pose_sets) {
    runtime::PoseSetRecord record{};
    record.id = data.intern(set.id);
    record.name = data.intern(set.name);
    record.strength = f32(set.strength);
    record.first_pose = static_cast<std::uint32_t>(data.poses.size());
    record.first_target = static_cast<std::uint32_t>(data.pose_targets.size());
    std::vector<std::optional<std::uint32_t>> target_of(set.targets.size());
    for (std::size_t index = 0; index < set.targets.size(); ++index) {
      const auto& target = set.targets[index];
      const auto at = find(target.slot ? slots : nodes, target.target_id);
      if (!at) continue;
      target_of[index] = static_cast<std::uint32_t>(data.pose_targets.size());
      data.pose_targets.push_back({static_cast<std::uint32_t>(target.slot ? runtime::TargetKind::slot : runtime::TargetKind::node),
                                   *at, target.channel, target.blend, f32(target.neutral)});
    }
    record.target_count = static_cast<std::uint32_t>(data.pose_targets.size()) - record.first_target;
    for (const auto& pose : set.poses) {
      runtime::PoseRecord out{};
      out.id = data.intern(pose.id);
      out.name = data.intern(pose.name);
      out.weight = f32(std::clamp(pose.weight, 0.0, 1.0));
      out.first_value = static_cast<std::uint32_t>(data.pose_values.size());
      out.control = runtime::kNone;
      if (pose.control) {
        out.control = control_of.at(*pose.control);
        out.axis = pose.axis;
        out.mode = pose.mode;
        out.input_min = f32(pose.mapping[0]);
        out.input_max = f32(pose.mapping[1]);
        out.curve_start = f32(pose.mapping[2]);
        out.curve_end = f32(pose.mapping[3]);
        out.output_min = f32(pose.mapping[4]);
        out.output_max = f32(pose.mapping[5]);
      }
      for (const auto& [target, value] : pose.values)
        if (target_of[target]) data.pose_values.push_back({*target_of[target], f32(value)});
      out.value_count = static_cast<std::uint32_t>(data.pose_values.size()) - out.first_value;
      pose_ids[pose.id] = static_cast<std::uint32_t>(data.poses.size());
      data.poses.push_back(out);
    }
    record.pose_count = static_cast<std::uint32_t>(data.poses.size()) - record.first_pose;
    if (record.pose_count > 0) data.pose_sets.push_back(record);
  }

  // Path attachments of the Path Follow entries that reached the program, and their targets.
  std::unordered_set<std::string> names;
  for (const auto& attachment : data.attachments) names.insert(std::string(data.text(attachment.name)));
  for (const auto& path : controls.paths) {
    const auto entry = find(constraints, path.constraint_id);
    const auto node = find(nodes, path.node_id);
    if (!entry || !node || data.constraints[*entry].kind != runtime::kConstraintKindPathFollow) continue;
    std::string name = path.name;
    for (int suffix = 2; !names.insert(name).second; ++suffix) name = path.name + " " + std::to_string(suffix);
    runtime::PathRecord record{*node, path.closed ? 1u : 0u, static_cast<std::uint32_t>(data.path_points.size()),
                               static_cast<std::uint32_t>(path.points.size())};
    for (const auto& point : path.points)
      data.path_points.push_back({f32(point[0]), f32(point[1]), f32(point[2]), f32(point[3]), f32(point[4])});
    data.path_follows.push_back({data.constraints[*entry].first_target + static_cast<std::uint32_t>(path.target),
                                 static_cast<std::uint32_t>(data.attachments.size())});
    data.attachments.push_back({data.intern(path.id), data.intern(name),
                                static_cast<std::uint32_t>(runtime::AttachmentKind::path),
                                static_cast<std::uint32_t>(data.paths.size())});
    data.paths.push_back(record);
  }
  std::ranges::sort(data.path_follows, {}, &runtime::PathFollowRecord::constraint_target);

  // Tracks follow each Action's own tracks.
  std::vector<runtime::TrackRecord> all_tracks;
  std::vector<runtime::KeyRecord> keys;
  for (auto& action : data.actions) {
    const auto first = static_cast<std::uint32_t>(all_tracks.size());
    for (std::uint32_t t = 0; t < action.track_count; ++t) {
      auto track = data.tracks[action.first_track + t];
      const auto first_key = static_cast<std::uint32_t>(keys.size());
      for (std::uint32_t k = 0; k < track.key_count; ++k) keys.push_back(data.keys[track.first_key + k]);
      track.first_key = first_key;
      all_tracks.push_back(track);
    }
    if (const auto found = controls.tracks.find(std::string(data.text(action.id))); found != controls.tracks.end()) {
      for (const auto& track : found->second) {
        std::optional<std::uint32_t> target;
        if (track.target_kind == runtime::kControlTargetKind) target = find(control_ids, track.target_id);
        if (track.target_kind == runtime::kPoseTargetKind) target = find(pose_ids, track.target_id);
        if (track.target_kind == runtime::kConstraintTargetKind) target = find(constraints, track.target_id);
        if (!target || track.keys.empty()) continue;
        runtime::TrackRecord record{track.target_kind, *target, track.channel, static_cast<std::uint32_t>(keys.size()),
                                    static_cast<std::uint32_t>(track.keys.size())};
        for (const auto& key : track.keys) {
          const auto interpolation = key.step ? runtime::Interpolation::step : runtime::Interpolation::linear;
          keys.push_back({f32(key.frame), f32(key.value), static_cast<std::uint32_t>(interpolation), 0, 0, 0, 0});
        }
        all_tracks.push_back(record);
      }
    }
    action.first_track = first;
    action.track_count = static_cast<std::uint32_t>(all_tracks.size()) - first;
  }
  data.tracks = std::move(all_tracks);
  data.keys = std::move(keys);
  return runtime::tools::write_json(data);
}

}  // namespace vecto::application
