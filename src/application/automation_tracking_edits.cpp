#include "vecto/core/automation_tracking.hpp"
#include "automation_command_scope.hpp"
#include "automation_tracking_support.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_settings.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_extent.hpp"
#include "vecto/core/tracking_progress.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

// API-028 (docs/slices/API-028-tracking.md): Create Motion Tracker, Add Tracking Point on an explicit frame's plate,
// track removal/renaming/settings, Track tags following tracks, Create Null and Stabilize through the desktop's
// TrackingCommands and ConstraintCommands. Explicit IDs become each command's (object and transient track) selection
// context; several values are one native command each, merged into one step; the caller's selection is restored.
namespace vecto::core {
namespace {
using namespace tracking_support;
using Step = std::function<ActionResult()>;
constexpr std::array kValueNames{"enabled", "locked", "key_smooth", "pattern_x", "pattern_y", "search_x", "search_y",
                                 "attach_x", "attach_y"};
bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}
std::vector<Uuid> children(const Document& document, const Uuid& id) {
  const auto* list = document.children_of(id);
  return list ? *list : std::vector<Uuid>{};
}
}  // namespace

TrackingEditReceipt AutomationCommands::edit_tracking(const AutomationState& expected, const TrackingEditRequest& request) {
  auto& session = editor_.session_;
  auto& tracking = editor_.tracking;
  TrackingEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  using Kind = TrackingEditKind;
  const auto kind = request.kind;
  const auto& document = session.document;
  auto& refused = receipt.refused;
  if (request.tracks.size() > kTrackingTracks || request.targets.size() > kTrackingTracks ||
      request.values.size() > kTrackingValues)
    return finish(refuse("limit_exceeded", "Name at most 64 tracks or targets and 8 values"));
  const auto history = session.history_revision;
  const auto recorded = [&](const std::string& label) {
    receipt.committed = true;
    receipt.history_recorded = session.history_revision != history;
    if (receipt.history_recorded) receipt.label = label.empty() && !session.undo.empty() ? session.undo.back().label : label;
    return finish();
  };

  if (kind == Kind::create) {
    const auto footage = node(document, request.footage);
    const auto* image = footage ? document.raster.find_image(*footage) : nullptr;
    if (!footage) refused.push_back({request.footage, {}, "not_found"});
    else if (!image || !image->video) refused.push_back({request.footage, {}, "not_eligible"});
    else if (locked(document, *footage)) refused.push_back({request.footage, {}, "locked"});
    if (!refused.empty()) return finish(refuse("refused_targets", "Name unlocked video footage; nothing changed"));
    if (const auto* existing = document.motion_tracking.for_footage(*footage)) {
      receipt.created.emplace_back(existing->owner.text());
      return recorded({});
    }
    const auto result = tracking.create(*footage);
    if (!result.ok) return finish(refuse("operation_failed", result.message));
    if (const auto* made = session.document.motion_tracking.for_footage(*footage)) receipt.created.emplace_back(made->owner.text());
    return recorded({});
  }

  // Every other edit names a tracker and (except bind's targets) its tracks.
  const auto id = node(document, request.tracker);
  const auto* tracker = id ? tracker_of(document, *id, false) : nullptr;
  if (!tracker) {
    refused.push_back({request.tracker, {}, id ? "not_tracker" : "not_found"});
    return finish(refuse("refused_targets", "Name a Motion Tracker; nothing changed"));
  }
  const auto owner = tracker->owner;
  if (document.effective_lock(owner, LockScope::full_branch)) refused.push_back({request.tracker, {}, "locked"});
  const auto tracks = tracks_of(*tracker, request.tracks, refused);
  if (kind != Kind::add_track && request.tracks.empty())
    return finish(refuse("invalid_request", "Name 1 to 64 tracks"));
  const bool unlocks_only = kind == Kind::track_values && request.values.size() == 1 && request.values.front().first == "locked";
  if (kind != Kind::create_nulls && kind != Kind::add_track && !unlocks_only)
    for (const auto& track : tracks)
      if (tracker->points.find(track)->locked) refused.push_back({std::string(track.text()), {}, "locked"});

  std::vector<Uuid> targets;
  if (kind == Kind::bind) {
    if (request.targets.empty()) return finish(refuse("invalid_request", "Name 1 to 64 target objects"));
    if (!request.constraint.empty() && request.constraint != "track" && request.constraint != "landmark")
      return finish(refuse("invalid_request", "constraint is track or landmark"));
    const auto index = node_index(document);
    for (const auto& name : request.targets) {
      const auto found = index.find(name);
      if (found == index.end()) refused.push_back({name, {}, "not_found"});
      else if (std::ranges::find(targets, found->second) != targets.end()) refused.push_back({name, {}, "duplicate"});
      else if (locked(document, found->second)) refused.push_back({name, {}, "locked"});
      else targets.push_back(found->second);
    }
  }
  if (kind == Kind::add_track) {
    if (!std::isfinite(request.position.x) || !std::isfinite(request.position.y))
      return finish(refuse("invalid_request", "x and y are finite source-pixel coordinates"));
    if (!tracking.available()) return finish(refuse("unavailable", tracking.unavailable_reason()));
    if (tracking.progress().running || tracking.camera_running() || tracking.armed_footage())
      return finish(refuse("busy", "Tracking analysis or a tracking pick mode is active; stop it first"));
  }
  if (kind == Kind::rename_tracks && (request.name.empty() || request.name.size() > 128))
    return finish(refuse("invalid_request", "name is 1 to 128 bytes"));

  // Track values: validated in full before the first native step.
  std::vector<Step> steps;
  if (kind == Kind::track_values) {
    if (request.values.empty()) return finish(refuse("invalid_request", "Name at least one value"));
    std::vector<TrackingCommands::BoxEdit> boxes;
    std::vector<TrackingCommands::AttachEdit> attach;
    for (const auto& track : tracks) {
      const auto& point = *tracker->points.find(track);
      boxes.push_back({track, point.pattern, point.search});
    }
    bool sized{};
    for (const auto& [name, value] : request.values) {
      const auto bad = [&](const char* code) { refused.push_back({{}, name, code}); };
      if (std::ranges::find(kValueNames, name) == kValueNames.end()) { bad("unknown_property"); continue; }
      const auto* flag = std::get_if<bool>(&value);
      const auto* number = std::get_if<double>(&value);
      if (name == "enabled" || name == "locked") {
        if (!flag) { bad("invalid_value"); continue; }
        const bool on = *flag;
        // Lock runs first, so the other values of the same call reach tracks it unlocks.
        if (name == "enabled") steps.push_back([&, on] { return tracking.set_enabled(owner, tracks, on); });
        else steps.insert(steps.begin(), [&, on] { return tracking.set_locked(owner, tracks, on); });
      } else if (name == "key_smooth") {
        if (!number || std::floor(*number) != *number || *number < 0 || *number > kTrackingKeySmoothMax) {
          bad("invalid_value");
          continue;
        }
        const int frames = static_cast<int>(*number);
        steps.push_back([&, frames] { return tracking.set_key_smooth(owner, tracks, frames); });
      } else if (name.starts_with("attach_")) {
        if (!number || !std::isfinite(*number)) { bad("invalid_value"); continue; }
        for (const auto& track : tracks) attach.push_back({track, name == "attach_y" ? 1 : 0, *number});
      } else {
        if (!number || !std::isfinite(*number) || *number <= 0) { bad("invalid_value"); continue; }
        const double limit = name.starts_with("pattern") ? kTrackingPatternMax : kTrackingSearchMax;
        if (*number > limit) { bad("invalid_value"); continue; }
        for (auto& box : boxes) {
          auto& extent = name.starts_with("pattern") ? box.pattern : box.search;
          (name.ends_with("_x") ? extent.x : extent.y) = *number;
        }
        sized = true;
      }
    }
    if (sized)
      for (const auto& track : tracks)
        if (tracker->points.find(track)->is_surface()) refused.push_back({std::string(track.text()), {}, "wrong_kind"});
    if (sized) steps.push_back([&, boxes] { return tracking.set_boxes(owner, boxes); });
    if (!attach.empty()) steps.push_back([&, attach] { return tracking.edit_attach(owner, attach); });
  }
  if (!refused.empty()) return finish(refuse("refused_targets", "One or more IDs or values cannot be used; nothing changed"));

  // The caller's transient track selection: borrowed as the context of Create Null / Stabilize / Add Tracking Point.
  const auto saved_tracks = tracking.selected_tracks(owner);
  AutomationCommandScope scope(editor_);
  ActionResult result{true, {}};
  std::string label;
  const auto before_children = children(document, owner);
  switch (kind) {
    case Kind::create: break;
    case Kind::add_track: {
      const auto* image = document.raster.find_image(document.motion_tracking.footage(owner));
      if (!image) { result = {false, "No footage — place this tracker inside a video"}; break; }
      const auto plate = plate_at(editor_, *image, request.frame);
      if (plate.refusal) {
        (void)scope.finish(false);
        return finish(plate.refusal);
      }
      scope.context({owner});
      result = tracking.arm(owner);
      if (result.ok) result = tracking.place(request.position, *plate.plate);
      tracking.disarm();
      // The new track is the sole track selection after placement.
      if (result.ok && !tracking.selected_tracks(owner).empty())
        receipt.created.emplace_back(tracking.selected_tracks(owner).front().text());
      label = "Add Tracking Point";
      break;
    }
    case Kind::remove_tracks: result = tracking.erase(owner, tracks); break;
    case Kind::rename_tracks: result = tracking.rename(owner, tracks, request.name); break;
    case Kind::track_values:
      for (const auto& step : steps)
        if (!(result = step()).ok) break;
      label = "Edit Tracks";
      break;
    case Kind::bind: {
      auto& constraints = editor_.constraints;
      scope.context(targets);
      if (constraints.eligible_owners().size() != targets.size()) {
        (void)scope.finish(false);
        for (const auto& target : targets) refused.push_back({std::string(target.text()), {}, "not_eligible"});
        return finish(refuse("refused_targets", "A target cannot receive a Track tag; nothing changed"));
      }
      const bool landmark = request.constraint == "landmark";  // API-045: Constraints › Landmark, then its track picker
      result = constraints.add_tags(landmark ? ObjectConstraintKind::landmark : ObjectConstraintKind::track);
      if (!result.ok) break;
      const auto created = session.selected_constraint_tags;
      for (const auto& tag : created) {
        receipt.created.emplace_back(tag.text());
        const auto* value = session.document.object_constraints.tag(tag);
        if (!value || value->targets.empty()) { result = {false, "The Track tag has no target entry"}; break; }
        if (!(result = tracking.add_track_targets(tag, value->targets.front().id, owner, tracks)).ok) break;
      }
      label = landmark ? "Add Landmark Constraint" : "Add Track Constraint";
      break;
    }
    case Kind::create_nulls:
    case Kind::stabilize:
      tracking.select_tracks(owner, tracks);
      result = kind == Kind::create_nulls ? tracking.create_nulls(owner) : tracking.stabilize(owner);
      if (result.ok && kind == Kind::create_nulls)
        for (const auto& child : children(session.document, owner))
          if (std::ranges::find(before_children, child) == before_children.end()) receipt.created.emplace_back(child.text());
      break;
  }
  tracking.select_tracks(owner, saved_tracks);
  const auto outcome = scope.finish(result.ok, label);
  if (!result.ok) {
    receipt.created.clear();
    return finish(refuse("operation_failed", result.message));
  }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  receipt.message = tracking.progress().message;
  return finish();
}
}  // namespace vecto::core
