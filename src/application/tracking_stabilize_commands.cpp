// Stabilize commands (docs/features/motion-tracking.md 4.7, 7): the Tracks list's Stabilize and
// the start of a Stabilize tag created from the Constraints menu.
#include "tracking_links.hpp"

#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_stabilize.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_stabilization.hpp"

#include <algorithm>

namespace vecto::core {

std::string stabilize_owner_problem(const Document& document, const Uuid& owner) {
  const auto* image = document.raster.find_image(owner);
  if (!image || !image->video) return "Stabilize belongs on footage: select a video";
  // One stabilization per footage: a 2-D Stabilize and a perspective one (or two perspective ones)
  // would compound their corrections on the same plate.
  if (!surface_stabilizes(document, owner).empty())
    return "The footage is already stabilized in perspective: edit its Corner Pin's Perspective Stabilize settings, or delete "
           "that graph first";
  return {};
}

namespace {
// The Reference Frame for `tag` from the source frame shown now (or `from`), snapped to the
// nearest frame its tracks (every track of `tracker` while it has none) are tracked on; none
// without any tracked frame.
std::optional<std::int64_t> snapped_reference(const EditorCore& editor, const Uuid& tracker, const ConstraintTag& tag,
                                              std::optional<std::int64_t> from = std::nullopt) {
  const auto& document = editor.session_.document;
  TrackConstraintLookup lookup(editor.session.evaluated_document(), editor.timeline_.current_frame, &document);
  const auto now = from ? from : stabilize_reference_now(lookup, tracker);
  if (!now) return std::nullopt;
  const bool targeted = std::ranges::any_of(tag.targets, [](const ConstraintTarget& target) { return target.track && !target.object.empty(); });
  return targeted ? stabilize_nearest_tracked(lookup, tag, *now) : stabilize_nearest_tracked(lookup, tracker, {}, *now);
}
// A Stabilize tag of the footage that follows no track yet (created from the Constraints menu).
bool waits_for_tracks(const ConstraintTag& tag) {
  return tag.kind == ObjectConstraintKind::stabilize && tag.enabled &&
         std::ranges::none_of(tag.targets, [](const ConstraintTarget& target) { return target.track && !target.object.empty(); });
}
}  // namespace

void start_stabilize_tag(const EditorCore& editor, const Uuid& owner, ConstraintTag& tag) {
  tag.channels = {true, true, false, false, false};
  const auto& document = editor.session_.document;
  const auto* tracker = document.motion_tracking.for_footage(owner);
  if (!tracker) return;
  TrackConstraintLookup lookup(editor.session.evaluated_document(), editor.timeline_.current_frame, &document);
  const auto now = stabilize_reference_now(lookup, tracker->owner);
  if (!now) return;
  tag.settings.reference_frame = snapped_reference(editor, tracker->owner, tag, now).value_or(*now);
}

ActionResult TrackingCommands::stabilize(Uuid tracker_id) {
  auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  const auto footage = document.motion_tracking.footage(tracker_id);
  if (footage.empty()) return {false, "No footage — place this tracker inside a video"};
  if (const auto problem = stabilize_owner_problem(document, footage); !problem.empty()) return {false, problem};
  if (document.effective_lock(footage, LockScope::full_branch) || document.effective_lock(footage, LockScope::transform))
    return {false, "The footage is locked"};
  const auto& selected = selected_tracks(tracker_id);
  if (selected.empty()) return {false, "Select the tracks to stabilize"};
  // One surface alone stabilizes in perspective (spec 7): a Corner Pin on the footage.
  if (selected.size() == 1)
    if (const auto* only = tracker->points.find(selected.front()); only && only->surface)
      return stabilize_perspective(tracker_id, selected.front());
  // List order (record order), so targets follow the Tracks list.
  std::vector<Uuid> ordered;
  for (const auto& point : tracker->points)
    if (std::ranges::find(selected, point.id) != selected.end()) ordered.push_back(point.id);
  const auto* stack = document.object_constraints.find(footage);
  auto tags = stack ? stack->tags : std::vector<ConstraintTag>{};
  // An existing Stabilize tag of this tracker gains the tracks it lacks; else one waiting for its
  // tracks (created from the Constraints menu) takes them.
  auto existing = std::ranges::find_if(tags, [&](const ConstraintTag& tag) {
    return tag.kind == ObjectConstraintKind::stabilize &&
           std::ranges::any_of(tag.targets, [&](const ConstraintTarget& target) { return target.object == tracker_id; });
  });
  const bool adopted = existing == tags.end() && (existing = std::ranges::find_if(tags, waits_for_tracks)) != tags.end();
  if (adopted)
    std::erase_if(existing->targets, [](const ConstraintTarget& target) { return target.object.empty() && !target.track; });
  const bool created = existing == tags.end();
  if (created) {
    ConstraintTag tag;
    tag.id = make_uuid_v7();
    tag.kind = ObjectConstraintKind::stabilize;
    tag.name = std::string(object_constraint_kind_label(tag.kind));
    start_stabilize_tag(editor_, footage, tag);
    tags.push_back(std::move(tag));
    existing = std::prev(tags.end());
  }
  auto& tag = *existing;
  const bool default_channels = tag.channels == ConstraintChannels{true, true, false, false, false};
  std::size_t added{};
  for (const auto& id : ordered) {
    if (std::ranges::any_of(tag.targets, [&](const ConstraintTarget& target) {
          return target.object == tracker_id && target.track && target.track->track == id;
        }))
      continue;
    const auto& point = *tracker->points.find(id);
    ConstraintTarget target;
    target.id = make_uuid_v7();
    target.object = tracker_id;
    target.track = ConstraintTrackRef{id, {point.seed.x + point.attach.x, point.seed.y + point.attach.y}};
    tag.targets.push_back(std::move(target));
    ++added;
  }
  if (!added) return {false, "Those tracks are already stabilized"};
  if (tag.targets.size() > 64) return {false, "Stabilize follows at most 64 tracks"};
  // A new (or adopted) tag's Reference Frame lands on a frame its tracks are tracked on.
  if (created || adopted) {
    const auto reference = snapped_reference(editor_, tracker_id, tag, created ? std::nullopt : std::optional{tag.settings.reference_frame});
    if (!reference) return {false, "The selected tracks have no tracked frames yet: track them first"};
    tag.settings.reference_frame = *reference;
  }
  // Two or more tracks also stabilize rotation and scale (unless the channels were changed).
  const auto tracked = std::ranges::count_if(tag.targets, [](const ConstraintTarget& target) { return target.track.has_value(); });
  if (default_channels && tracked >= 2) tag.channels = {};
  const auto id = tag.id;
  auto candidate = document;
  if (!candidate.object_constraints.set(footage, std::move(tags))) return {false, "Cannot stabilize this footage"};
  auto result = editor_.structural_action(created || adopted ? "Stabilize" : "Add Stabilize Tracks",
                                          [&] { document = std::move(candidate); return true; });
  // The tag (and its footage) becomes the selection, so its settings show at once; the selection
  // change is part of this step, not a separate undo entry.
  if (result.ok) {
    (void)editor_.session.set_selection({footage}, footage, false);
    editor_.session_.selected_constraint_tags = {id};
    editor_.session_.selected_effect.reset();
    editor_.session_.selected_point_tag.reset();
  }
  return result;
}

ActionResult TrackingCommands::set_stabilize_reference(const std::vector<Uuid>& tags) {
  const auto& document = editor_.session_.document;
  TrackConstraintLookup lookup(editor_.session.evaluated_document(), editor_.timeline_.current_frame, &document);
  std::vector<PropertyEdit> edits;
  for (const auto& id : tags) {
    const auto owner = document.object_constraints.owner_of_tag(id);
    const auto* stack = owner ? document.object_constraints.find(*owner) : nullptr;
    const auto tag = stack ? std::ranges::find(stack->tags, id, &ConstraintTag::id) : std::vector<ConstraintTag>::const_iterator{};
    if (!stack || tag == stack->tags.end() || tag->kind != ObjectConstraintKind::stabilize) continue;
    const auto target = std::ranges::find_if(tag->targets, [](const auto& entry) { return entry.track && !entry.object.empty(); });
    if (target == tag->targets.end()) continue;
    // The shown source frame, snapped to the nearest frame the tag's tracks are tracked on.
    const auto now = stabilize_reference_now(lookup, target->object);
    if (const auto snapped = now ? stabilize_nearest_tracked(lookup, *tag, *now) : std::nullopt)
      edits.push_back({constraint_tag_address(id, kStabilizeReferenceFrame), double(*snapped)});
  }
  if (edits.empty()) return {false, "The Stabilize tracks have no tracked frame to use as the Reference Frame: track them first"};
  return ConstraintCommands(editor_).edit_properties(edits, "Set Reference Here");
}

}  // namespace vecto::core
