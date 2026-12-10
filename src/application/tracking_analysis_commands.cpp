// Analysis masks and the known lens of a Motion Tracker (TRACK-002 T2b-1; spec 9, 11.2, 12.1).
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/lens_calibration.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/motion_tracking_chunks.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/surface_pin.hpp"
#include <algorithm>
#include <cstdio>

namespace vecto::core {
namespace {
std::string older_note(const std::string& what) {
  return what + " · tracked results stay as they are and show as older until Retrack";
}
} // namespace
ActionResult TrackingCommands::add_masks(Uuid tracker_id, const std::vector<Uuid>& shapes, TrackingMaskMode mode) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before editing analysis masks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  std::size_t skipped{}, added{};
  const auto footage = document.motion_tracking.footage(tracker_id);
  if (shapes.empty()) { tracker.masks.push_back({{}, mode}); ++added; }
  for (const auto& shape : shapes) {
    const bool usable = tracking_mask_shape_kind(document, shape) && shape != footage && shape != tracker_id &&
        std::ranges::none_of(tracker.masks, [&](const TrackingMask& m) { return m.shape == shape; });
    if (!usable) { ++skipped; continue; }
    tracker.masks.push_back({shape, mode}); ++added;
  }
  if (tracker.masks.size() > kTrackingMaskLimit) return {false, "A Motion Tracker holds at most " + std::to_string(kTrackingMaskLimit) + " analysis masks"};
  if (!added) return {false, skipped ? "Pick shapes or groups of shapes (each once)" : "Nothing to add"};
  const auto result = editor_.structural_action(added == 1 ? "Add Analysis Mask" : "Add Analysis Masks",
      [&] { return document.motion_tracking.set(tracker); });
  if (result.ok && skipped) status(std::to_string(skipped) + (skipped == 1 ? " object skipped: not a shape" : " objects skipped: not shapes"));
  else if (result.ok && std::ranges::any_of(tracker.masks, [](const TrackingMask& m) { return !m.shape.empty(); })) status(older_note("Analysis masks changed"));
  return result;
}
ActionResult TrackingCommands::set_mask_shape(Uuid tracker_id, std::size_t index, Uuid shape) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before editing analysis masks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (index >= current->masks.size()) return {false, "The analysis mask no longer exists"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  if (!shape.empty()) {
    if (shape == tracker_id || shape == document.motion_tracking.footage(tracker_id) || !tracking_mask_shape_kind(document, shape))
      return {false, "An analysis mask is a shape or a group of shapes"};
    for (std::size_t i = 0; i < current->masks.size(); ++i)
      if (i != index && current->masks[i].shape == shape) return {false, "That shape is already an analysis mask of this tracker"};
  }
  if (current->masks[index].shape == shape) return {true, {}};
  auto tracker = *current;
  tracker.masks[index].shape = shape;
  const auto result = editor_.structural_action(shape.empty() ? "Clear Analysis Mask" : "Set Analysis Mask",
      [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) status(older_note("Analysis masks changed"));
  return result;
}
ActionResult TrackingCommands::set_mask_mode(Uuid tracker_id, const std::vector<std::size_t>& indices, TrackingMaskMode mode) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before editing analysis masks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  bool changed{};
  for (const auto index : indices)
    if (index < tracker.masks.size() && tracker.masks[index].mode != mode) { tracker.masks[index].mode = mode; changed = true; }
  if (!changed) return {true, {}};
  const auto result = editor_.structural_action(mode == TrackingMaskMode::include ? "Include Analysis Mask" : "Exclude Analysis Mask",
      [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) status(older_note("Analysis masks changed"));
  return result;
}
ActionResult TrackingCommands::move_mask(Uuid tracker_id, std::size_t index, int offset) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before editing analysis masks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  const auto target = std::int64_t(index) + offset;
  if (index >= current->masks.size() || target < 0 || target >= std::int64_t(current->masks.size()) || !offset) return {true, {}};
  auto tracker = *current;
  const auto moved = tracker.masks[index];
  tracker.masks.erase(tracker.masks.begin() + std::ptrdiff_t(index));
  tracker.masks.insert(tracker.masks.begin() + std::ptrdiff_t(target), moved);
  const auto result = editor_.structural_action("Reorder Analysis Masks", [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) status(older_note("Analysis mask order changed"));
  return result;
}
ActionResult TrackingCommands::remove_masks(Uuid tracker_id, std::vector<std::size_t> indices) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before editing analysis masks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  std::ranges::sort(indices, std::greater{});
  indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
  auto tracker = *current;
  bool shaped{};
  for (const auto index : indices)
    if (index < tracker.masks.size()) {
      shaped = shaped || !tracker.masks[index].shape.empty();
      tracker.masks.erase(tracker.masks.begin() + std::ptrdiff_t(index));
    }
  if (tracker.masks.size() == current->masks.size()) return {true, {}};
  const auto result = editor_.structural_action("Remove Analysis Mask", [&] { return document.motion_tracking.set(tracker); });
  if (result.ok && shaped) status(older_note("Analysis masks changed"));
  return result;
}
std::vector<Uuid> TrackingCommands::pinned_inserts(Uuid tracker_id) const {
  std::vector<Uuid> owners;
  const auto& document = editor_.session_.document;
  for (const auto& owner : graph_objects(document))
    for (const auto& [ref, pin] : surface_pins(document, owner))
      if (pin.surface.tracker == tracker_id && std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
  return owners;
}
ActionResult TrackingCommands::holdout_from_mask(Uuid tracker_id, std::size_t index) {
  auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (index >= tracker->masks.size() || tracker->masks[index].shape.empty()) return {false, "Pick the mask's shape first"};
  const auto shape = tracker->masks[index].shape;
  const auto inserts = pinned_inserts(tracker_id);
  if (inserts.empty()) return {false, "Pin artwork to one of this tracker's surfaces first (Pin to Surface)"};
  if (!valid_procedural_reference(document, Uuid{}, ProceduralReferenceRule::mask_source, AnimationValue{shape.text()}))
    return {false, "That shape cannot be a Mask source"};
  Document candidate = document;
  std::vector<Uuid> created;
  for (const auto& insert : inserts) {
    const auto* board = candidate.owning_artboard(insert);
    if (!board) continue;
    MaskObjectIntent mask;
    mask.name = std::string(candidate.name_of(shape)) + " Holdout";
    mask.source = shape;
    mask.mask.invert = true; // the insert is removed where the shape (the foreground) is
    const auto id = candidate.masks.create(HierarchyTarget{board->id, insert, 0}, std::move(mask));
    const auto world = id.empty() ? std::nullopt : candidate.world_matrix(id);
    if (!world) return {false, "A Mask cannot be added to a locked or Instance artwork"};
    // Follow parent from its current world placement: the coverage stays the shape's own.
    auto placed = *candidate.masks.find(id);
    placed.anchor = *world;
    if (!candidate.masks.replace(std::move(placed))) return {false, "The holdout Mask was refused"};
    created.push_back(id);
  }
  if (created.empty()) return {false, "The pinned artworks are not on an artboard"};
  const auto result = editor_.structural_action(created.size() == 1 ? "Holdout from Mask" : "Holdouts from Mask", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = created;
    editor_.session_.selection.primary = created.back();
    return true;
  });
  if (result.ok) status(std::to_string(created.size()) + (created.size() == 1 ? " pinned artwork holds out " : " pinned artworks hold out ") +
      std::string(document.name_of(shape)) + " (an inverted Mask object; edit or feather it there)");
  return result;
}
ActionResult TrackingCommands::set_lens(Uuid tracker_id, const TrackingLens& lens, const std::string& label) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before editing the lens calibration"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  const double width = current->source.width, height = current->source.height;
  if (lens.known && (!width || !height)) return {false, "Place a track first: the lens is calibrated against the footage frame"};
  if (!valid_tracking_lens(lens, width, height))
    return {false, "The lens must be invertible over the whole frame (lower the distortion or raise the focal length)"};
  if (current->lens == lens) return {true, {}};
  auto tracker = *current;
  tracker.lens = lens;
  // Surface keys: the corners stay, their position is the projective centre under the new lens.
  std::size_t refused{};
  for (std::size_t i = 0; i < tracker.points.size(); ++i) {
    const auto& point = tracker.points[i];
    if (!point.is_surface()) continue;
    bool moves{};
    for (const auto& anchor : point.anchors) {
      if (!surface_quad_usable(anchor.corners, width, height, lens)) ++refused;
      moves = moves || surface_centre(anchor.corners, lens) != anchor.position;
    }
    // Tracked samples too: a surface's position is its corners' projective centre under the lens
    // (derived, not measured), so consumers never step at keys; the corners stay as tracked.
    std::vector<TrackCorners> quads;
    auto samples = point.samples && tracker.frames ? tracking_observations(tracker, point, &quads) : std::vector<TrackObservation>{};
    bool resampled{};
    for (std::size_t k = 0; k < samples.size() && k < quads.size(); ++k) {
      if (!samples[k].valid) continue;
      const auto centre = surface_centre(quads[k], lens);
      resampled = resampled || centre != samples[k].position;
      samples[k].position = centre;
    }
    if (!moves && !resampled) continue;
    auto& written = tracker.points.write(i);
    for (auto& anchor : written.anchors) {
      anchor.position = surface_centre(anchor.corners, lens);
      if (anchor.frame == written.seed_frame) written.seed = anchor.position;
    }
    if (resampled) written.samples = finish_tracking_samples(pack_tracking_samples(*tracker.frames, samples, quads));
  }
  if (refused) return {false, std::to_string(refused) + (refused == 1 ? " surface key leaves" : " surface keys leave") +
      " the invertible lens area: change the calibration or move those corners first"};
  // A scrub/typed field edits inside its gesture's transaction (one undo step for the gesture);
  // the combo, Reset and commands are their own undo step.
  ActionResult result;
  if (editor_.session_.transaction) {
    auto candidate = document;
    if (!candidate.motion_tracking.set(tracker)) return {false, "Invalid lens calibration"};
    editor_.session_.document = std::move(candidate);
    editor_.evaluate();
    result = {true, {}};
  } else result = editor_.structural_action(label, [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) status(older_note("Lens calibration changed"));
  return result;
}
ActionResult TrackingCommands::apply_measured_lens(Uuid tracker_id, const TrackingLens& lens, double width, double height,
                                                   const std::string& label) {
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (!lens.known) return {false, "The lens has no calibration to apply"};
  const double footage_width = tracker->source.width, footage_height = tracker->source.height;
  if (!footage_width || !footage_height) return {false, "Place a track first: the lens is calibrated against the footage frame"};
  const auto scaled = tracking_lens_for_frame(lens, width, height, footage_width, footage_height);
  if (!scaled) {
    char text[200];
    std::snprintf(text, sizeof text, "The lens was measured on a %.0f x %.0f frame; the footage is %.0f x %.0f (another crop or orientation)",
                  width, height, footage_width, footage_height);
    return {false, text};
  }
  return set_lens(tracker_id, *scaled, label);
}
} // namespace vecto::core
