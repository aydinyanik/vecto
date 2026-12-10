#include "tracking_links.hpp"

#include "constraint_offsets.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {
constexpr double kDegrees = 180.0 / std::numbers::pi;

// Re-captures the references of the tag's targets that are valid (or held) now.
bool recapture(const EditorCore& editor, ConstraintTag& tag) {
  const auto& shown = editor.session.evaluated_document();
  TrackConstraintLookup lookup(shown, editor.timeline_.current_frame, &editor.session_.document);
  bool changed{};
  for (auto& target : tag.targets) {
    if (!target.track) continue;
    // A surface target captures its four corners with the reference (Surface Follow's fit).
    const auto* tracker = shown.motion_tracking.find(target.object);
    const auto* point = tracker ? tracker->points.find(target.track->track) : nullptr;
    const bool surface = point && point->surface;
    constexpr double unset = std::numeric_limits<double>::quiet_NaN();
    TrackCorners corners{{{unset, unset}, {unset, unset}, {unset, unset}, {unset, unset}}};
    const auto now = lookup.sample(target, true, surface ? &corners : nullptr);
    // A surface sample without stored corners keeps the earlier reference (never unset zeros).
    if (surface && !std::ranges::all_of(corners, [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); })) continue;
    const auto captured = surface ? std::optional{corners} : std::nullopt;
    if (!now.valid || (now.source == target.track->reference && captured == target.track->corners)) continue;
    target.track->reference = now.source;
    target.track->corners = captured;
    changed = true;
  }
  return changed;
}
}  // namespace

bool track_recapture_references(const EditorCore& editor, ConstraintTag& tag) { return recapture(editor, tag); }

void track_hold_pose(const EditorCore& editor, const Uuid& owner, std::vector<ConstraintTag>& tags, ConstraintTag& tag) {
  (void)recapture(editor, tag);
  // The owner stays where it is now: its pose after the tag when the tag applies, else before it.
  const auto* published = constraint_tag_state(editor.frame.constraint_tags(), tag.id);
  const auto& shown = editor.session.evaluated_document();
  const auto hold = published ? std::optional{published->applied ? published->solved : published->incoming}
                              : shown.world_matrix(owner);
  if (!hold) return;
  const auto preview = preview_constraint_tag(editor, owner, tags, tag.id);
  if (!preview) return;
  for (auto& target : tag.targets)
    if (const auto held = track_held_offset(shown, owner, *hold, tag, target, &*preview)) target = *held;
}

std::optional<ConstraintTarget> track_held_offset(const Document& shown, const Uuid& owner, const AffineTransform& pose,
                                                  const ConstraintTag& tag, const ConstraintTarget& target,
                                                  const ConstraintTagState* state) {
  if (!state || !target.track) return std::nullopt;
  const auto frame = std::ranges::find(state->targets, target.id, &ConstraintTargetState::target);
  if (frame == state->targets.end() || !frame->framed || !frame->valid) return std::nullopt;
  const auto axes_inverse = inverse(frame->frame_stretch);
  if (!axes_inverse) return std::nullopt;
  const auto* transform = shown.transform_of(owner);
  const auto mine = constraint_pose(pose, transform ? transform->origin : Point{});
  const auto& axes = frame->frame_stretch;
  const double angle = std::atan2(axes.b, axes.a) * kDegrees;
  const double factor = std::sqrt(std::abs(axes.a * axes.d - axes.b * axes.c));
  const auto mask = constraint_written_channels(tag);
  auto result = target;
  result.offset_position = transform_point(*axes_inverse, {mine.position.x - frame->frame_position.x,
                                                           mine.position.y - frame->frame_position.y});
  result.offset_rotation = mask.rotation ? std::remainder(mine.rotation - angle, 360.0) : 0.0;
  const bool scales = mask.scale_x || mask.scale_y;
  result.offset_scale = {scales && factor > 1e-12 ? mine.scale.x / factor : 1.0,
                         scales && factor > 1e-12 ? mine.scale.y / factor : 1.0};
  if (!mask.scale_x) result.offset_scale.x = 1;
  if (!mask.scale_y) result.offset_scale.y = 1;
  return result;
}

bool track_target_valid(const ConstraintTagState* state, const Uuid& target) {
  if (!state) return false;
  const auto frame = std::ranges::find(state->targets, target, &ConstraintTargetState::target);
  return frame != state->targets.end() && frame->valid && frame->framed;
}

std::optional<AffineTransform> track_offset_map(const ConstraintTagState* state, const Uuid& target) {
  if (!state) return std::nullopt;
  const auto frame = std::ranges::find(state->targets, target, &ConstraintTargetState::target);
  if (frame == state->targets.end() || !frame->framed) return std::nullopt;
  return inverse(frame->frame_stretch);
}

// --- Commands -----------------------------------------------------------------------------------
namespace {
// A target entry of a Track tag, its owner's stack and the tag inside it.
struct TagEdit final {
  Uuid owner;
  std::vector<ConstraintTag> tags;
  ConstraintTag* tag{};
};
std::optional<TagEdit> track_tag_edit(const Document& document, const Uuid& id, std::string& refusal) {
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!owner) { refusal = "Constraint no longer exists"; return std::nullopt; }
  TagEdit edit{*owner, document.object_constraints.find(*owner)->tags, nullptr};
  edit.tag = &*std::ranges::find(edit.tags, id, &ConstraintTag::id);
  if (!constraint_kind_follows_tracks(edit.tag->kind)) { refusal = "Only Track, Stabilize and Landmark constraints follow tracks"; return std::nullopt; }
  return edit;
}
}  // namespace

ActionResult TrackingCommands::set_track_target(Uuid tag, Uuid entry, TrackRef track) {
  return add_track_targets(tag, entry, track.tracker, track.track.empty() ? std::vector<Uuid>{} : std::vector{track.track});
}

ActionResult TrackingCommands::add_track_targets(Uuid tag, Uuid entry, Uuid tracker_id, const std::vector<Uuid>& tracks) {
  auto& document = editor_.session_.document;
  std::string refusal;
  auto edit = track_tag_edit(document, tag, refusal);
  if (!edit) return {false, refusal};
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Pick a track of a Motion Tracker"};
  if (tracks.empty()) return {false, "Select the tracks to follow in the Motion Tracker, or click a marker"};
  auto& value = *edit->tag;
  auto at = std::ranges::find(value.targets, entry, &ConstraintTarget::id);
  if (at == value.targets.end()) return {false, "Constraint target no longer exists"};
  std::size_t index = static_cast<std::size_t>(at - value.targets.begin());
  bool first = true;
  for (const auto& track : tracks) {
    if (!tracker->points.find(track)) continue;
    const auto followed = std::ranges::any_of(value.targets, [&](const ConstraintTarget& target) {
      return target.object == tracker_id && target.track && target.track->track == track;
    });
    if (followed && !(first && value.targets[index].track && value.targets[index].track->track == track)) continue;
    if (!first) {
      ConstraintTarget added;
      added.id = make_uuid_v7();
      value.targets.insert(value.targets.begin() + static_cast<std::ptrdiff_t>(++index), added);
    }
    auto& target = value.targets[index];
    // A different tracker's or a cleared entry starts its capture fresh; the same track keeps it.
    if (target.object != tracker_id || !target.track || target.track->track != track) {
      target.object = tracker_id;
      const auto& point = *tracker->points.find(track);
      target.track = ConstraintTrackRef{track, {point.seed.x + point.attach.x, point.seed.y + point.attach.y}};
      target.selection = {};
      target.pin.reset();
    }
    first = false;
  }
  if (first) return {false, "Those tracks are already followed"};
  if (value.targets.size() > 64) return {false, "A constraint follows at most 64 targets"};
  // Stabilize moves the plate by its tracks' motion: there is no follower pose to hold.
  if (value.kind == ObjectConstraintKind::track) track_hold_pose(editor_, edit->owner, edit->tags, value);
  auto candidate = document;
  if (!candidate.object_constraints.set(edit->owner, std::move(edit->tags)))
    return {false, value.kind == ObjectConstraintKind::stabilize
                       ? "Choose tracks of a Motion Tracker inside this footage"
                       : "Choose tracks of a Motion Tracker on the same artboard that does not contain this object"};
  return editor_.structural_action(tracks.size() > 1 ? "Follow Tracks" : "Set Track Target",
                                   [&] { document = std::move(candidate); return true; });
}

ActionResult TrackingCommands::create_nulls(Uuid tracker_id) {
  auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  auto ids = selected_tracks(tracker_id);
  if (ids.empty()) return {false, "Select the tracks to create Nulls for"};
  const auto* board = document.owning_artboard(tracker_id);
  if (!board) return {false, "The Motion Tracker has no artboard"};
  if (document.motion_tracking.footage(tracker_id).empty()) return {false, "No footage — place this tracker inside a video"};
  // List order (record order), so names and rows follow the Tracks list.
  std::vector<Uuid> ordered;
  ordered.reserve(ids.size());
  for (const auto& point : tracker->points)
    if (std::ranges::find(ids, point.id) != ids.end()) ordered.push_back(point.id);
  const auto& shown = editor_.session.evaluated_document();
  TrackConstraintLookup lookup(shown, editor_.timeline_.current_frame, &document);
  const auto tracker_world = shown.world_matrix(tracker_id);
  const auto footage_world = shown.world_matrix(lookup.footage(tracker_id));
  const auto tracker_inverse = tracker_world ? inverse(*tracker_world) : std::nullopt;
  if (!tracker_inverse || !footage_world) return {false, "The Motion Tracker has no invertible placement"};
  auto candidate = document;
  const auto* children = candidate.children_of(tracker_id);
  std::size_t index = children ? children->size() : 0;
  std::size_t untracked{};
  for (const auto& id : ordered) {
    const auto& point = *tracker->points.find(id);
    ConstraintTarget target;
    target.id = make_uuid_v7();
    target.object = tracker_id;
    target.track = ConstraintTrackRef{id, {point.seed.x + point.attach.x, point.seed.y + point.attach.y}};
    // On its attach point now (the nearest valid sample of the interval when lost here); a surface
    // also captures its corners (Surface Follow).
    TrackCorners corners{};
    if (const auto now = lookup.sample(target, true, point.surface ? &corners : nullptr); now.valid) {
      target.track->reference = now.source;
      if (point.surface) target.track->corners = corners;
    } else ++untracked;
    // On the displayed plate (a perspective-stabilized footage's warp included), where its Track puts it.
    std::string problem;
    const auto at = lookup.to_displayed(tracker_id, target.track->reference, &problem);
    if (!at) return {false, problem.empty() ? "The tracker has no tracked footage size yet" : problem};
    TransformIntent transform;
    transform.position = transform_point(*tracker_inverse, transform_point(*footage_world, *at));
    const auto null = candidate.create_group({board->id, tracker_id, index++}, transform, point.name);
    if (null.empty()) return {false, "The Motion Tracker's hierarchy is locked"};
    ConstraintTag tag;
    tag.id = make_uuid_v7();
    tag.kind = ObjectConstraintKind::track;
    tag.name = "Track";
    tag.channels = constraint_default_channels(ObjectConstraintKind::track);
    tag.targets.push_back(std::move(target));
    if (!candidate.object_constraints.set(null, {std::move(tag)})) return {false, "Cannot constrain the new Null"};
  }
  auto result = editor_.structural_action(ordered.size() == 1 ? "Create Null" : "Create Nulls",
                                          [&] { document = std::move(candidate); return true; });
  if (!result.ok) return result;
  // The tracker and its track selection stay selected (the next step drags artwork onto a Null).
  select_tracks(tracker_id, std::move(ids));
  result.message = std::to_string(ordered.size()) + (ordered.size() == 1 ? " Null" : " Nulls") + " created under " +
                   std::string(document.name_of(tracker_id)) +
                   (untracked ? " (" + std::to_string(untracked) + " not tracked here: placed on their seed)" : "");
  return result;
}
}  // namespace vecto::core
