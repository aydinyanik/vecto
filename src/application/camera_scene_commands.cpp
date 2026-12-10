// Scene alignment of a camera solve and its canvas picks (TRACK-003 T3b; motion-tracking.md 4.9
// steps 5-8, 11.3; camera_scene.hpp). The alignment is the tracker's structural scene intent: the
// landmarks the user picked. Each command is one undo step (or the open edit transaction's, for the
// known distance's scrub field); nothing is written into the solve, its cameras or its observations.
#include "camera_scene_content.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/length_unit.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace vecto::core {
namespace {
std::string decimal(double value, int digits) {
  char text[64];
  std::snprintf(text, sizeof text, "%.*f", digits, value);
  return text;
}
// A length in the artboard's units ("2.00 cm", "120 px").
std::string length_text(const Document& document, const Uuid& tracker, double pixels) {
  const auto* board = document.owning_artboard(tracker);
  const auto unit = board ? board->settings.unit : LengthUnit::pixels;
  return decimal(length_from_pixels(pixels, unit), unit == LengthUnit::pixels ? 0 : 2) + " " + std::string(length_unit_symbol(unit));
}
std::string track_name(const MotionTrackerIntent& tracker, const Uuid& track) {
  const auto* point = tracker.points.find(track);
  return point ? point->name : std::string("a deleted track");
}
// A command's message with what the alignment did to the scene's placements (apply_scene's message).
std::string with_carry(std::string text, const std::string& carried) {
  return carried.empty() ? text : text + " · " + carried;
}
} // namespace

namespace {
// The artboard point the scene origin sits on: the tracker's artboard centre (Z = 0).
Point scene_anchor(const Document& document, const Uuid& tracker) {
  const auto* board = document.owning_artboard(tracker);
  return board ? Point{board->width / 2, board->height / 2} : Point{};
}
} // namespace

// One alignment edit of `tracker_id`: one undo step, or the open transaction's. The scene's 3-D
// content moves with the scene in the same step (camera_scene_content.hpp): the message says how
// many placements kept their place on the plate.
ActionResult TrackingCommands::apply_scene(Uuid tracker_id, const CameraSceneAlignment& scene, std::string_view label) {
  auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (tracker->scene == scene) return {true, {}};
  auto value = *tracker;
  value.scene = scene;
  auto candidate = document;
  if (!candidate.motion_tracking.set(std::move(value))) return {false, "Invalid scene alignment"};
  SceneCarry carried;
  if (tracker->solve)
    carried = carry_scene_content(candidate, tracker_id, camera_scene_frame(*tracker->solve, tracker->scene),
                                  camera_scene_frame(*tracker->solve, scene));
  const auto before = editor_.snapshot();
  document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history(std::string(label), before);
  return {true, scene_carry_text(carried)};
}

// The tracker an alignment edits, or why it cannot be edited.
const MotionTrackerIntent* TrackingCommands::scene_tracker_edit(Uuid tracker_id, std::string& refusal) const {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) refusal = "Select a Motion Tracker";
  else if (document.effective_lock(tracker_id, LockScope::full_branch)) refusal = "Motion Tracker is locked";
  else if (camera_job_ && tracker_ == tracker_id) refusal = "Camera Track is running; Stop it first";
  return refusal.empty() ? tracker : nullptr;
}

ActionResult TrackingCommands::set_scene_ground(Uuid tracker_id, Uuid origin, Uuid axis, Uuid plane) {
  std::string refusal;
  const auto* tracker = scene_tracker_edit(tracker_id, refusal);
  if (!tracker) return {false, refusal};
  std::string problem;
  const auto aligned = tracker->solve ? scene_ground_alignment(*tracker->solve, tracker->scene, origin, axis, plane,
                                                                    scene_anchor(editor_.session_.document, tracker_id), problem)
                                           : std::nullopt;
  if (!aligned) return {false, problem.empty() ? scene_unusable_reason(nullptr, true) : problem};
  auto result = apply_scene(tracker_id, *aligned, "Set Ground / Origin");
  if (result.ok) result.message = with_carry("Ground set: origin " + track_name(*tracker, origin) + ", X toward " + track_name(*tracker, axis) +
                                                  ", ground through " + track_name(*tracker, plane), result.message);
  return result;
}

ActionResult TrackingCommands::set_scene_directions(Uuid tracker_id, Uuid up, Uuid forward) {
  std::string refusal;
  const auto* tracker = scene_tracker_edit(tracker_id, refusal);
  if (!tracker) return {false, refusal};
  std::string problem;
  const auto aligned = tracker->solve ? scene_direction_alignment(*tracker->solve, tracker->scene, up, forward, problem)
                                           : std::nullopt;
  if (!aligned) return {false, problem.empty() ? scene_unusable_reason(nullptr, false) : problem};
  auto result = apply_scene(tracker_id, *aligned, "Set Up / Forward");
  if (result.ok)
    result.message = with_carry("Scene oriented: up toward " + track_name(*tracker, up) + ", forward toward " + track_name(*tracker, forward),
                                result.message);
  return result;
}

ActionResult TrackingCommands::set_scene_origin(Uuid tracker_id, Uuid origin) {
  std::string refusal;
  const auto* tracker = scene_tracker_edit(tracker_id, refusal);
  if (!tracker) return {false, refusal};
  std::string problem;
  const auto aligned = tracker->solve ? scene_origin_alignment(*tracker->solve, tracker->scene, origin,
                                                                    scene_anchor(editor_.session_.document, tracker_id), problem)
                                           : std::nullopt;
  if (!aligned) return {false, problem.empty() ? scene_unusable_reason(nullptr, true) : problem};
  auto result = apply_scene(tracker_id, *aligned, "Set Origin Here");
  if (result.ok) result.message = with_carry("Scene origin on " + track_name(*tracker, origin), result.message);
  return result;
}

ActionResult TrackingCommands::set_known_distance(Uuid tracker_id, Uuid a, Uuid b, double distance) {
  std::string refusal;
  const auto* tracker = scene_tracker_edit(tracker_id, refusal);
  if (!tracker) return {false, refusal};
  std::string problem;
  const auto aligned = tracker->solve ? scene_distance_alignment(*tracker->solve, tracker->scene, a, b, distance, problem)
                                           : std::nullopt;
  if (!aligned) return {false, problem.empty() ? scene_unusable_reason(nullptr, true) : problem};
  auto result = apply_scene(tracker_id, *aligned, "Set Known Distance");
  if (result.ok) result.message = with_carry(track_name(*tracker, a) + " to " + track_name(*tracker, b) + " is " +
                                                  length_text(editor_.session_.document, tracker_id, distance) + ": the scene is scaled",
                                              result.message);
  return result;
}

ActionResult TrackingCommands::set_scene_distance(Uuid tracker_id, double distance) {
  std::string refusal;
  const auto* tracker = scene_tracker_edit(tracker_id, refusal);
  if (!tracker) return {false, refusal};
  const auto& scene = tracker->scene;
  if (scene.distance_a.empty()) return {false, "Set Known Distance first: pick two landmarks"};
  return set_known_distance(tracker_id, scene.distance_a, scene.distance_b, distance);
}

ActionResult TrackingCommands::reset_scene_alignment(Uuid tracker_id) {
  std::string refusal;
  const auto* tracker = scene_tracker_edit(tracker_id, refusal);
  if (!tracker) return {false, refusal};
  auto result = apply_scene(tracker_id, {}, "Reset Scene Alignment");
  if (result.ok) result.message = with_carry("The scene uses the solve's default frame", result.message);
  return result;
}

// --- Picks ---------------------------------------------------------------------------------------
ActionResult TrackingCommands::begin_scene_pick(Uuid tracker_id, ScenePickKind kind, std::vector<Uuid> objects) {
  cancel_scene_pick();
  if (kind == ScenePickKind::none) return {true, {}};
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  const bool placing = kind == ScenePickKind::place_landmark || kind == ScenePickKind::place_ground;
  if (!placing) {
    std::string refusal;
    if (!scene_tracker_edit(tracker_id, refusal)) return {false, refusal};
  }
  const bool depth = kind != ScenePickKind::directions && kind != ScenePickKind::place_landmark;
  if (const auto reason = scene_unusable_reason(tracker->solve.get(), depth); !reason.empty()) return {false, reason};
  if (kind == ScenePickKind::place_ground && !scene_ground_height(camera_scene_frame(*tracker->solve, tracker->scene)))
    return {false, "Set Ground first: a card on the ground needs the aligned ground"};
  show_point_cloud = true;
  scene_pick_ = {kind, tracker_id, {}, std::move(objects)};
  status(scene_pick_prompt());
  return {true, scene_pick_prompt()};
}

void TrackingCommands::cancel_scene_pick() { scene_pick_ = {}; }

std::string TrackingCommands::scene_pick_prompt() const {
  const auto n = scene_pick_.picks.size();
  switch (scene_pick_.kind) {
    case ScenePickKind::none: return {};
    case ScenePickKind::ground:
      return n == 0 ? "Set Ground (1 of 3): click the origin landmark (a ring of the point cloud) — Esc cancels"
             : n == 1 ? "Set Ground (2 of 3): click the landmark the X axis points to"
                      : "Set Ground (3 of 3): click a third landmark on the ground";
    case ScenePickKind::directions:
      return n == 0 ? "Set Up / Forward (1 of 2): click a landmark straight above the forward direction — Esc cancels"
                    : "Set Up / Forward (2 of 2): click the landmark that should be straight ahead";
    case ScenePickKind::origin: return "Set Origin (1 of 1): click the landmark for the scene origin — Esc cancels";
    case ScenePickKind::distance:
      return n == 0 ? "Known Distance (1 of 2): click the first landmark — Esc cancels"
             : n == 1 ? "Known Distance (2 of 2): click the second landmark"
                      : "Known Distance: type the real distance between the two landmarks in the Distance field, then press Enter";
    case ScenePickKind::place_landmark:
      return scene_pick_.objects.empty() ? "Add Card on Landmark: click a landmark (a ring of the point cloud) — Esc cancels"
                                         : "Place on Landmark: click a landmark (a ring of the point cloud) for the selected artwork — Esc cancels";
    case ScenePickKind::place_ground:
      return scene_pick_.objects.empty() ? "Add Card on Ground: click the plate where the card lies on the ground — Esc cancels"
                                         : "Place on Ground: click the plate where the selected artwork lies on the ground — Esc cancels";
  }
  return {};
}

ActionResult TrackingCommands::pick_scene_landmark(Uuid track) {
  auto& pick = scene_pick_;
  if (pick.kind == ScenePickKind::none || pick.kind == ScenePickKind::place_ground) return {false, "Click the plate"};
  if (pick.kind == ScenePickKind::distance && pick.picks.size() == 2) return {false, "Enter the distance, or press Esc"};
  if (std::ranges::find(pick.picks, track) != pick.picks.end()) return {false, "That landmark is picked already: pick another one"};
  pick.picks.push_back(track);
  select_tracks(pick.tracker, pick.picks);  // the picked landmarks are ringed in the point cloud
  const auto needed = pick.kind == ScenePickKind::ground ? 3u : pick.kind == ScenePickKind::directions || pick.kind == ScenePickKind::distance ? 2u : 1u;
  if (pick.picks.size() < needed || pick.kind == ScenePickKind::distance) {
    status(scene_pick_prompt());
    return {true, scene_pick_prompt()};
  }
  const auto done = std::move(pick);
  scene_pick_ = {};
  ActionResult result;
  switch (done.kind) {
    case ScenePickKind::ground: result = set_scene_ground(done.tracker, done.picks[0], done.picks[1], done.picks[2]); break;
    case ScenePickKind::directions: result = set_scene_directions(done.tracker, done.picks[0], done.picks[1]); break;
    case ScenePickKind::origin: result = set_scene_origin(done.tracker, done.picks[0]); break;
    case ScenePickKind::place_landmark: result = place_in_scene(done.tracker, done.objects, ScenePlacement::landmark, done.picks[0]); break;
    default: break;
  }
  if (!result.ok && done.kind != ScenePickKind::place_landmark) {
    // A refused pick (collinear, a direction pick on a depth solve...) keeps the earlier picks: retry the last one.
    scene_pick_ = done;
    scene_pick_.picks.pop_back();
  }
  status(result.message);
  return result;
}

ActionResult TrackingCommands::pick_scene_point(Point source) {
  if (scene_pick_.kind != ScenePickKind::place_ground) return {false, "Click a landmark of the point cloud"};
  const auto done = std::move(scene_pick_);
  scene_pick_ = {};
  auto result = place_in_scene(done.tracker, done.objects, ScenePlacement::ground, {}, source);
  if (!result.ok) scene_pick_ = done;  // above the horizon or off the lens: click again
  status(result.message);
  return result;
}

ActionResult TrackingCommands::set_layer_3d(Uuid tracker_id, Uuid layer) {
  if (editor_.session_.transaction) return {false, "Finish the current edit first"};
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  if (!layer.empty() && !tracker_layer_3d_candidate(document, tracker_id, layer))
    return {false, "Pick a 3D Layer on the footage's artboard"};
  if (tracker->layer_3d == layer) return {true, {}};
  auto value = *tracker;
  value.layer_3d = layer;
  auto candidate = document;
  if (!candidate.motion_tracking.set(std::move(value))) return {false, "Invalid 3D Layer"};
  auto result = editor_.structural_action("Set Tracker 3D Layer", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (!result.ok) return result;
  result.message = layer.empty() ? "New 3D content of this tracker goes into the artboard's 3D Layer"
                                 : "New 3D content of this tracker goes into " + std::string(editor_.session_.document.name_of(layer));
  status(result.message);
  return result;
}

ActionResult TrackingCommands::confirm_known_distance(double distance) {
  if (scene_pick_.kind != ScenePickKind::distance || scene_pick_.picks.size() != 2) return {false, "Pick two landmarks first"};
  const auto done = scene_pick_;
  auto result = set_known_distance(done.tracker, done.picks[0], done.picks[1], distance);
  if (result.ok) scene_pick_ = {};
  status(result.message);
  return result;
}

std::optional<double> TrackingCommands::scene_pair_distance(Uuid tracker_id) const {
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker || !tracker->solve) return std::nullopt;
  const auto frame = camera_scene_frame(*tracker->solve, tracker->scene);
  if (scene_pick_.kind == ScenePickKind::distance && scene_pick_.tracker == tracker_id && scene_pick_.picks.size() == 2)
    return scene_landmark_distance(*tracker->solve, frame, scene_pick_.picks[0], scene_pick_.picks[1]);
  if (tracker->scene.distance_a.empty()) return std::nullopt;
  return scene_landmark_distance(*tracker->solve, frame, tracker->scene.distance_a, tracker->scene.distance_b);
}

std::string TrackingCommands::scene_status(Uuid tracker_id) const {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker || !tracker->solve || !camera_solve_published(tracker->solve->outcome)) return {};
  const auto& scene = tracker->scene;
  const auto frame = camera_scene_frame(*tracker->solve, scene);
  std::string text;
  if (scene.orientation == SceneOrientation::ground)
    text = "Ground: " + track_name(*tracker, scene.basis) + " → X " + track_name(*tracker, scene.axis) + ", plane " + track_name(*tracker, scene.plane) +
           (scene.origin != scene.basis ? ", origin " + track_name(*tracker, scene.origin) : std::string{});
  else if (scene.orientation == SceneOrientation::directions)
    text = "Up " + track_name(*tracker, scene.plane) + ", forward " + track_name(*tracker, scene.axis);
  else if (!scene.origin.empty()) text = "Origin " + track_name(*tracker, scene.origin);
  else text = "Not aligned (the solve's default frame)";
  if (!scene.distance_a.empty())
    text += " · " + track_name(*tracker, scene.distance_a) + " to " + track_name(*tracker, scene.distance_b) + " = " +
            length_text(document, tracker_id, scene.distance);
  if (!frame.note.empty()) text += " · " + frame.note + " (left out)";
  return text;
}
} // namespace vecto::core
