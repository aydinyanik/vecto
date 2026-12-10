// Placement in the solved scene (TRACK-003 T3b; motion-tracking.md 4.9 steps 9-11, 6.2 Landmark;
// cameras-and-3d-cards.md 3): the selected artwork is wrapped, by the shared hierarchy move that
// wrapping creation uses, in one "Scene Placement" Group with 3D on, placed in the tracker's aligned
// scene and drawn through the Solved Camera. The artwork's own transforms stay as they are (the
// Group's pivot is their bounds centre), so the placement is undone or reverted by removing one Group.
// Size (review M3): a new Card is a sixth of the plate's short side on the plate at its depth, and
// existing artwork keeps its plate size (the Group is scaled by depth / focal), at any scene scale.
#include "camera_scene_content.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_family.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/solved_camera_frame.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace vecto::core {
namespace {
double distance(const ScenePoint& a, const ScenePoint& b) noexcept { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
} // namespace

Uuid TrackingCommands::scene_tracker(const std::vector<Uuid>& objects) const {
  const auto& document = editor_.session_.document;
  const auto* board = objects.empty() ? document.find_artboard(editor_.session_.active_artboard_id) : document.owning_artboard(objects.front());
  if (!board) return {};
  Uuid published, solved;
  for (const auto& tracker : document.motion_tracking.all()) {
    const auto* owner = document.owning_artboard(tracker.owner);
    if (!owner || owner->id != board->id || !tracker.solve) continue;
    if (camera_solve_published(tracker.solve->outcome)) {
      if (board->output_camera && solved_camera_of(document, tracker.owner) == *board->output_camera) return tracker.owner;
      if (published.empty()) published = tracker.owner;
    }
    if (solved.empty()) solved = tracker.owner;
  }
  return published.empty() ? solved : published;
}

ActionResult TrackingCommands::place_in_scene(Uuid tracker_id, const std::vector<Uuid>& objects, ScenePlacement where, Uuid track,
                                              std::optional<Point> source) {
  if (editor_.session_.transaction) return {false, "Finish the current edit first"};
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Solve the footage's camera first (Motion Tracker › Camera Track)"};
  if (const auto reason = scene_unusable_reason(tracker->solve.get(), where == ScenePlacement::ground); !reason.empty()) return {false, reason};
  const auto& solve = *tracker->solve;
  const bool rotation_only = solve.outcome == CameraSolveOutcome::rotation_only;
  const auto frame = camera_scene_frame(solve, tracker->scene);
  // The artwork: hierarchy roots sharing one parent on the tracker's artboard; never the plate, a
  // tracker or a camera.
  // No artwork: a new Card (a Rectangle named "Card") becomes the placed artwork.
  auto roots = document.hierarchy_roots(objects);
  const bool card = roots.empty();
  const auto* board = document.owning_artboard(tracker_id);
  if (!board) return {false, "The Motion Tracker has no artboard"};
  const auto footage = document.motion_tracking.footage(tracker_id);
  // A new Card goes into the tracker's 3D Layer (made below when the artboard has none), so it shares
  // that scene with the tracker's other 3-D content; existing artwork is wrapped where it is.
  auto parent = card ? std::nullopt : document.parent_of(roots.front());
  for (const auto& root : roots) {
    const auto* owner = document.owning_artboard(root);
    if (!board || !owner || owner->id != board->id) return {false, "Place artwork on the footage's artboard"};
    if (document.parent_of(root) != parent) return {false, "Place artwork that shares one parent"};
    if (root == footage || document.motion_tracking.find(root) || camera_of(document, root) ||
        std::ranges::any_of(document.motion_tracking.all(), [&](const MotionTrackerIntent& t) {
          for (auto at = document.motion_tracking.footage(t.owner); !at.empty();) {
            if (at == root) return true;
            const auto up = document.parent_of(at);
            if (!up) break;
            at = *up;
          }
          return false;
        }))
      return {false, "Place artwork, not the footage, a Motion Tracker or a camera"};
    if (document.effective_lock(root, LockScope::hierarchy)) return {false, "The artwork's hierarchy is locked"};
  }
  // The camera on the shown frame (Hold: the nearest solved one) faces the card.
  TrackConstraintLookup lookup(editor_.session.evaluated_document(), editor_.timeline_.current_frame, &document);
  const auto shown = lookup.frame_of(tracker_id);
  auto now = tracker->frames ? solved_camera_now(solve, *tracker->frames, shown, true) : std::nullopt;
  if (!now)
    if (const auto* reference = camera_solve_scene_reference(solve)) now = SolvedCameraNow{*reference, {}, true};
  if (!now) return {false, "The camera solve has no camera"};
  const auto eye = scene_camera(frame, now->camera);
  const ScenePoint centre{board->width / 2, board->height / 2, 0};
  // Directions sit at the default framing distance: the artwork keeps about its size on the plate.
  const double framing = std::max(1.0, distance(eye.center, centre));
  ScenePoint at{};
  std::array<double, 9> rotation{};
  std::optional<Uuid> follow_target;
  std::string label, message;
  switch (where) {
    case ScenePlacement::origin:
      label = "Place at Scene Origin";
      if (rotation_only) {
        if (tracker->scene.orientation != SceneOrientation::directions)
          return {false, "A rotation-only scene has no ground: pick Up and Forward first (Tracker tab › Scene › Set Up / Forward), or place it on a landmark"};
        follow_target = tracker->scene.axis;
        const auto p = scene_landmark(solve, frame, *follow_target, framing);
        if (!p) return {false, "The Forward landmark is not part of this solve: set Up / Forward again"};
        at = *p;
        rotation = scene_card_facing(eye, at, true);
        message = "Placed straight ahead (the Forward direction) at the Landmark tag's Distance";
      } else {
        at = frame.origin_picked ? frame.anchor : centre;
        // On the ground plane under the origin (an origin picked off the ground keeps the ground; M1).
        const auto ground = scene_ground_height(frame);
        const bool raised = ground && std::abs(at[1] - *ground) > 1e-6 * std::max(1.0, std::abs(*ground));
        if (ground) at[1] = *ground;
        rotation = ground ? scene_card_on_ground(eye.center, at) : scene_card_facing(eye, at, false);
        message = !ground ? "Placed at the scene origin, facing the camera (no ground is set)"
                  : raised ? "Placed on the ground under the scene origin"
                           : "Placed on the ground at the scene origin";
      }
      break;
    case ScenePlacement::landmark: {
      label = "Place on Landmark";
      const auto p = scene_landmark(solve, frame, track, framing);
      const auto* point = tracker->points.find(track);
      if (!p || !point) return {false, (point ? point->name : std::string("That track")) + " is not a landmark of the camera solve"};
      at = *p;
      follow_target = track;
      rotation = scene_card_facing(eye, at, frame.orientation != SceneOrientation::none);
      message = "Placed on " + point->name + " (a Landmark tag keeps it there)";
      break;
    }
    case ScenePlacement::ground: {
      label = "Place on Ground";
      const auto ground = scene_ground_height(frame);
      if (!ground) return {false, "Set Ground first (Tracker tab › Scene): a card on the ground needs the aligned ground"};
      if (now->held) return {false, "This frame has no solved camera: move to a solved frame"};
      const auto p = source ? scene_ground_point(solve, frame, now->camera, *source, *ground) : std::nullopt;
      if (!p) return {false, "That point does not see the ground (above the horizon or outside the lens): click lower on the ground"};
      at = *p;
      rotation = scene_card_on_ground(eye.center, at);
      message = "Placed on the ground";
      break;
    }
  }
  // The size on the plate (M3): the depth in front of the shown camera sets the scale.
  double depth = scene_depth(eye, at);
  if (!(depth > 0) || !std::isfinite(depth)) depth = framing;
  auto candidate = document;
  std::optional<Point> card_centre;
  if (card) {
    const Point at_centre{board->width / 2, board->height / 2};
    const auto layer = ensure_tracker_layer_3d(candidate, tracker_id);
    if (layer.empty()) return {false, "The tracker's 3D Layer could not be made: the artboard's hierarchy is locked"};
    if (candidate.effective_lock(layer, LockScope::hierarchy)) return {false, "The tracker's 3D Layer is locked"};
    if (const auto layer_world = spatial_world(candidate, layer); !layer_world || !rigid(*layer_world))
      return {false, "The tracker's 3D Layer is scaled or sheared: reset its scale, or pick another one (Tracker tab › Scene › 3D Layer)"};
    parent = layer;
    const auto* layer_children = parent ? candidate.children_of(*parent) : nullptr;
    const auto id = candidate.create_rectangle({board->id, parent, layer_children ? layer_children->size() : board->children.size()},
                                               TransformIntent{at_centre});
    auto* shape = id.empty() ? nullptr : candidate.find_primitive(id);
    if (!shape) return {false, "The artboard's hierarchy is locked"};
    auto sized = *shape;
    sized.width = sized.height = scene_card_size(*tracker, depth).value_or(std::max(16.0, std::round(std::min(board->width, board->height) / 4)));
    if (!candidate.replace_primitive(id, std::move(sized)) || !candidate.rename_node(id, "Card")) return {false, "The Card could not be created"};
    roots = {id};
    card_centre = at_centre;
  }
  // The parent's 3-D placement: the artboard, or a rigid Group.
  SpatialMatrix parent_world;
  if (parent && !candidate.find_artboard(*parent)) {
    const auto placed = spatial_world(candidate, *parent);
    if (!placed || !rigid(*placed)) return {false, "Place artwork at the artboard's top level or inside an unscaled Group"};
    parent_world = *placed;
  }
  const auto parent_inverse = inverse(parent_world);
  if (!parent_inverse) return {false, "The parent transform is singular"};
  // The artwork's bounds centre in the parent's space: the Group's pivot (its local space at identity).
  // Draw items are in workspace space: back through the artboard's own placement first (M2).
  std::optional<Rect> bounds;
  const auto inverse_board = inverse(affine_from(board->transform));
  for (const auto& item : editor_.evaluation_.evaluator().scene().items) {
    bool member{};
    for (std::optional<Uuid> cursor{item.owner}; cursor && !member; cursor = candidate.parent_of(*cursor))
      member = std::ranges::find(roots, *cursor) != roots.end();
    if (!member || !inverse_board || item.local_bounds.empty()) continue;
    const auto placed_bounds = transformed_bounds(item.local_bounds, compose(*inverse_board, item.world_matrix));
    bounds = bounds ? united(*bounds, placed_bounds) : placed_bounds;
  }
  const Point centre_artboard = card_centre ? *card_centre : bounds ? Point{bounds->x + bounds->width / 2, bounds->y + bounds->height / 2}
                                                                   : Point{centre[0], centre[1]};
  // A new Card sits at `card_centre` in its parent's own space already (the 3D Layer's, or the artboard's).
  const auto pivot = card_centre ? SpatialPoint{card_centre->x, card_centre->y, 0} : parent_inverse->map({centre_artboard.x, centre_artboard.y, 0});
  const auto placed = parent_inverse->map({at[0], at[1], at[2]});
  // The card's orientation in the parent's axes (rigid: its rotation part).
  std::array<double, 9> local{};
  for (std::size_t r = 0; r < 3; ++r)
    for (std::size_t c = 0; c < 3; ++c)
      for (std::size_t k = 0; k < 3; ++k) local[r * 3 + c] += parent_inverse->m[r * 4 + k] * rotation[k * 3 + c];
  const auto euler = solved_euler(local, nullptr);
  const auto* siblings = parent ? candidate.children_of(*parent) : &board->children;
  std::size_t insertion = siblings->size();
  for (const auto& root : roots)
    if (const auto found = std::ranges::find(*siblings, root); found != siblings->end())
      insertion = std::min(insertion, std::size_t(found - siblings->begin()));
  const auto group = candidate.create_group({board->id, parent, insertion}, {}, card ? "Card Placement" : "Scene Placement");
  if (group.empty() || !editor_.hierarchy.stage_hierarchy_move(candidate, roots, {board->id, group, 0}, true))
    return {false, "The artwork could not be wrapped for placement"};
  auto* transform = candidate.mutable_transform(group);
  if (!transform) return {false, "The artwork could not be wrapped for placement"};
  transform->origin = {pivot.x, pivot.y};
  transform->spatial.enabled = true;
  transform->spatial.origin_z = pivot.z;
  transform->position = {placed.x, placed.y};
  transform->spatial.position_z = placed.z;
  transform->spatial.rotation_x = euler[0];
  transform->spatial.rotation_y = euler[1];
  transform->rotation = euler[2];
  // Existing artwork keeps its plate size at its depth (the camera's focal length in artboard px is
  // the plate's scale times the solve's pixel focal length); a new Card is sized already.
  if (!card) {
    const auto plate = scene_plate_map(editor_.session.evaluated_document(), editor_.timeline_.current_frame, document, tracker_id, *tracker);
    const double focal = plate ? plate->scale * solve.lens.focal : 0;
    if (focal > 0 && std::isfinite(depth / focal)) {
      transform->scale = {depth / focal, depth / focal};
      transform->spatial.scale_z = depth / focal;
    }
  }
  // A landmark placement follows its landmark: re-solves and realignment move the card with it.
  if (follow_target) {
    ConstraintTag tag;
    tag.id = make_uuid_v7();
    tag.kind = ObjectConstraintKind::landmark;
    tag.name = "Landmark";
    tag.channels = constraint_default_channels(ObjectConstraintKind::landmark);
    tag.settings.landmark_distance = framing;
    ConstraintTarget target;
    target.id = make_uuid_v7();
    target.object = tracker_id;
    target.track = ConstraintTrackRef{*follow_target, {}};
    tag.targets.push_back(std::move(target));
    if (!candidate.object_constraints.set(group, {std::move(tag)})) return {false, "The Landmark tag could not be added"};
  }
  // Drawn through the Solved Camera: it becomes the artboard's output camera (the counted camera
  // assignment) only where the artboard has none; another output camera stays (routing is the
  // user's choice; review m1) and the status says how to switch.
  const auto camera = solved_camera_of(candidate, tracker_id);
  if (camera.empty()) return {false, "The Solved Camera was deleted: Solve again to create it"};
  const auto* destination = candidate.find_artboard(board->id);
  const bool assign = !destination->output_camera;
  const auto other = destination->output_camera && *destination->output_camera != camera ? *destination->output_camera : Uuid{};
  if (assign && !candidate.set_output_camera(board->id, camera)) return {false, "The Solved Camera cannot be this artboard's output camera"};
  auto result = editor_.structural_action(label, [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = {group};
    editor_.session_.selection.primary = group;
    return true;
  });
  if (!result.ok) return result;
  if (card) message = "New Card (a Rectangle to restyle, or drop artwork into its Card Placement Group) " + std::string(1, char(std::tolower(message[0]))) +
                     message.substr(1);
  // Another output camera: say so first (the line is shown elided).
  if (!other.empty())
    message = "Drawn through “" + std::string(editor_.session_.document.name_of(other)) +
              "”, not the Solved Camera: to see it on the plate, select the Solved Camera and choose Create › Objects › "
              "Camera / 3D › Make Selected Camera Active Output · " + message;
  result.message = message + (assign ? " · the Solved Camera is now the output camera" : "");
  status(result.message);
  return result;
}
} // namespace vecto::core
