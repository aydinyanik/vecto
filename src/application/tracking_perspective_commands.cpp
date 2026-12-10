// Perspective stabilization commands (TRACK-002; docs/features/motion-tracking.md 4.7, 7): Stabilize
// on one surface track drives a Corner Pin on the footage through a Perspective Stabilize graph
// (surface_stabilize.hpp), and Set Reference Here for it.
#include "tracking_links.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_stabilize.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_stabilization.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// The style definition holding `effect` among `owner`'s own styles.
std::optional<EffectSelection> effect_selection(const Document& doc, const Uuid& owner, const Uuid& effect) {
  const auto* appearance = doc.appearance.appearance_of(owner);
  if (!appearance) return std::nullopt;
  for (const auto& tag_id : appearance->style_tags)
    if (const auto* tag = doc.appearance.find_style_tag(tag_id))
      if (const auto* entries = doc.effects.effect_entries(tag->definition))
        if (std::ranges::any_of(*entries, [&](const EffectEntry& entry) { return entry.id == effect; }))
          return EffectSelection{tag->definition, effect};
  return std::nullopt;
}
// The Reference Frame now: the source frame shown, snapped to the nearest frame `surface` is
// tracked on, as a source frame number; none without a tracked frame.
std::optional<double> reference_now(const EditorCore& editor, const Uuid& tracker, const Uuid& surface) {
  const auto& document = editor.session_.document;
  TrackConstraintLookup lookup(editor.session.evaluated_document(), editor.timeline_.current_frame, &document);
  const auto now = stabilize_reference_now(lookup, tracker);
  const auto snapped = now ? stabilize_nearest_tracked(lookup, tracker, {surface}, *now) : std::nullopt;
  const auto number = snapped ? stabilize_frame_number(document, tracker, *snapped) : std::nullopt;
  return number ? std::optional{double(*number)} : std::nullopt;
}
}  // namespace

ActionResult TrackingCommands::stabilize_perspective(Uuid tracker_id, Uuid surface_id) {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  const auto* surface = tracker ? tracker->points.find(surface_id) : nullptr;
  if (!surface || !surface->surface) return {false, "Select one surface track to stabilize in perspective"};
  const auto footage = document.motion_tracking.footage(tracker_id);
  if (footage.empty()) return {false, "No footage — place this tracker inside a video"};
  const TrackRef ref{tracker_id, surface_id};
  if (std::ranges::any_of(surface_stabilizes(document, footage), [&](const auto& entry) { return entry.second.surface == ref; }))
    return {false, "The footage already holds \"" + surface->name + "\" still: edit its Perspective Stabilize settings on the Corner Pin"};
  if (const auto problem = stabilize_owner_problem(document, footage); !problem.empty()) return {false, problem};
  if (const auto* stack = document.object_constraints.find(footage);
      stack && std::ranges::any_of(stack->tags, [](const ConstraintTag& tag) { return tag.kind == ObjectConstraintKind::stabilize; }))
    return {false, "The footage already has a Stabilize tag: delete it before stabilizing in perspective (the corrections would compound)"};
  if (document.effective_lock(footage, LockScope::full_branch)) return {false, "The footage is locked"};
  const auto reference = reference_now(editor_, tracker_id, surface_id);
  if (!reference) return {false, "\"" + surface->name + "\" has no tracked frame to use as the Reference Frame: track it first"};
  auto candidate = document;
  // A new Corner Pin first in the footage's stack (its incoming rectangle is the plate, and objects
  // attached to the footage's tracks follow its warp; tracking_plate_warp.hpp), Destinations resting
  // on the plate.
  const auto effect = candidate.effects.add_effect(footage, EffectType::corner_pin);
  const auto selection = effect.empty() ? std::nullopt : effect_selection(candidate, footage, effect);
  if (!selection) return {false, "Cannot add a Corner Pin to the footage"};
  if (const auto* entries = candidate.effects.effect_entries(selection->definition, selection->effect); entries && entries->front().id != effect &&
      !candidate.effects.move_effect(selection->definition, effect, 0))
    return {false, "Cannot add a Corner Pin to the footage"};
  const double frame = editor_.timeline_.current_frame;
  const auto* board = candidate.owning_artboard(footage);
  RectangleEvaluator evaluator;
  const auto evaluated = evaluator.evaluate_frame(candidate, frame, board ? std::optional{board->id} : std::nullopt);
  const auto source = evaluated.scene ? corner_pin_source_in(*evaluated.scene, effect) : std::nullopt;
  if (!source) return {false, "The footage has no visible bounds on this frame"};
  EffectProperties properties;
  auto& patch = properties.corner_pin.emplace();
  patch.coordinate_mode = CornerPinCoordinateMode::destinations;
  const auto values = corner_pin_coordinates_for(CornerPinCoordinateMode::destinations, *source, corner_pin_quad({}, *source));
  for (std::size_t i = 0; i < 8; ++i) patch.*corner_pin_patch_coordinates[i] = values[i];
  if (!candidate.effects.set_effect_properties({*selection}, properties)) return {false, "Cannot set up the Corner Pin"};
  auto tag = make_surface_stabilize(candidate, footage, effect, ref, *reference);
  if (!tag) return {false, "Cannot build the Perspective Stabilize graph"};
  auto graphs = candidate.object_of(footage)->node_graphs;
  graphs.push_back(std::move(*tag));
  if (!candidate.replace_node_graphs(footage, std::move(graphs))) return {false, "Cannot stabilize this footage"};
  auto result = editor_.structural_action("Stabilize Perspective", [&] { editor_.session_.document = std::move(candidate); return true; });
  // The footage and its pin become the selection: the Perspective Stabilize settings show at once.
  if (result.ok) {
    (void)editor_.session.set_selection({footage}, footage, false);
    editor_.session_.selected_constraint_tags.clear();
    editor_.session_.selected_effect = *selection;
    editor_.session_.selected_point_tag.reset();
    result.message = "Stabilized \"" + surface->name + "\" in perspective: the Corner Pin holds it where it is on the Reference Frame";
  }
  return result;
}

ActionResult TrackingCommands::set_perspective_reference(const std::vector<Uuid>& footages) {
  const auto& document = editor_.session_.document;
  // Every selected stabilize, each with its own snapped value (another footage's numbering or a
  // surface tracked on other frames), in one transaction.
  std::vector<std::pair<AnimationPropertyAddress, double>> edits;
  for (const auto& footage : footages)
    for (const auto& [ref, stabilize] : surface_stabilizes(document, footage))
      if (const auto reference = reference_now(editor_, stabilize.surface.tracker, stabilize.surface.track))
        edits.emplace_back(surface_stabilize_address(footage, ref.tag, stabilize.node, SurfaceStabilizePort::reference), *reference);
  if (edits.empty()) return {false, "The stabilized surface has no tracked frame to use as the Reference Frame: track it first"};
  auto opened = editor_.session.begin_transaction("Set Reference Here");
  if (!opened.ok) return opened;
  for (const auto& [address, value] : edits)
    if (const auto result = editor_.node_graphs.edit_graph_values({address}, value); !result.ok) {
      (void)editor_.session.cancel_transaction();
      return result;
    }
  return editor_.session.commit_transaction();
}

std::optional<double> TrackingCommands::perspective_reference_snapped(const TrackRef& surface, double number) const {
  const auto& document = editor_.session_.document;
  TrackConstraintLookup lookup(editor_.session.evaluated_document(), editor_.timeline_.current_frame, &document);
  const auto pts = stabilize_frame_pts(document, surface.tracker, std::llround(number));
  const auto snapped = pts ? stabilize_nearest_tracked(lookup, surface.tracker, {surface.track}, *pts) : std::nullopt;
  const auto frame = snapped ? stabilize_frame_number(document, surface.tracker, *snapped) : std::nullopt;
  return frame ? std::optional{double(*frame)} : std::nullopt;
}
}  // namespace vecto::core
