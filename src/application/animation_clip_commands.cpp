// Timeline commands for animation clips: Create Clip, Flatten, delete, Edit Source and the clip
// selection. Document semantics live in src/document/animation_clip_document.cpp.
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/retarget_map.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
}  // namespace

ActionResult TimelineCommands::create_animation_clip(const std::vector<Uuid>& objects, Uuid* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before creating a clip");
  const auto before = editor_.snapshot();
  Uuid clip;
  if (auto refusal = editor_.session_.document.create_animation_clip(objects, &clip); !refusal.empty())
    return failure(std::move(refusal));
  if (created) *created = clip;
  // Moved keys left their tracks, so their selection would name keys elsewhere.
  auto& selection = editor_.timeline_.timeline_selection;
  selection.keys.clear();
  selection.tracks.clear();
  selection.primary_key.reset();
  selection.clips = {clip};
  editor_.evaluate();
  editor_.push_history("Create Clip", before);
  return success();
}

ActionResult TimelineCommands::flatten_animation_clips(const std::vector<Uuid>& clips) {
  if (editor_.session_.transaction) return failure("Finish the active edit before flattening a clip");
  if (clips.empty()) return failure("Select a clip to flatten");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& clip : clips)
    if (auto refusal = candidate.flatten_animation_clip(clip); !refusal.empty()) return failure(std::move(refusal));
  editor_.session_.document = std::move(candidate);
  auto& selection = editor_.timeline_.timeline_selection;
  selection.keys.clear();
  selection.tracks.clear();
  selection.primary_key.reset();
  editor_.sync_animation_layer_view();
  editor_.evaluate();
  editor_.push_history(clips.size() == 1 ? "Flatten Clip to Keys" : "Flatten Clips to Keys", before);
  return success();
}

ActionResult TimelineCommands::delete_animation_clips(const std::vector<Uuid>& clips) {
  if (editor_.session_.transaction) return failure("Finish the active edit before deleting a clip");
  if (clips.empty()) return failure("Select a clip to delete");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& clip : clips)
    if (!candidate.delete_animation_clip(clip)) return failure("That clip no longer exists");
  editor_.session_.document = std::move(candidate);
  editor_.sync_animation_layer_view();
  editor_.evaluate();
  editor_.push_history(clips.size() == 1 ? "Delete Clip" : "Delete Clips", before);
  return success();
}

ActionResult TimelineCommands::rename_animation_source(const Uuid& source, std::string name) {
  if (editor_.session_.transaction) return failure("Finish the active edit before renaming a clip");
  if (name.empty()) return failure("A clip needs a name");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.rename_animation_source(source, std::move(name)))
    return failure("That clip source no longer exists");
  editor_.push_history("Rename Clip", before);
  return success();
}

ActionResult TimelineCommands::assign_animation_sources(const std::vector<Uuid>& sources, std::optional<Uuid> character) {
  if (editor_.session_.transaction) return failure("Finish the active edit before assigning an Action");
  if (sources.empty()) return failure("Select an Action first");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& id : sources)
    if (auto refusal = candidate.set_animation_source_character(id, character); !refusal.empty())
      return failure(std::move(refusal));
  editor_.session_.document = std::move(candidate);
  editor_.push_history(character ? "Assign Action" : "Unassign Action", before);
  return success();
}

ActionResult TimelineCommands::set_animation_sources_loop(const std::vector<Uuid>& sources, bool loop) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing Loop");
  if (sources.empty()) return failure("Select an Action first");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& id : sources)
    if (!candidate.set_animation_source_loop(id, loop)) return failure("That Action no longer exists");
  editor_.session_.document = std::move(candidate);
  editor_.push_history("Action Loop", before);
  return success();
}

ActionResult TimelineCommands::create_action_from_range(const Uuid& character, double start, double end,
                                                        std::string name, Uuid* created_source, Uuid* created_clip,
                                                        std::optional<bool> loop) {
  if (editor_.session_.transaction) return failure("Finish the active edit before making an Action");
  const auto before = editor_.snapshot();
  Uuid source;
  Uuid clip;
  Document candidate = editor_.session_.document;
  if (auto refusal = candidate.create_animation_action_from_range(character, {start, end}, std::move(name), &source,
                                                                  &clip);
      !refusal.empty())
    return failure(std::move(refusal));
  if (loop) (void)candidate.set_animation_source_loop(source, *loop);
  editor_.session_.document = std::move(candidate);
  if (created_source) *created_source = source;
  if (created_clip) *created_clip = clip;
  // Keys inside the range left their tracks, so their selection would name keys elsewhere.
  auto& selection = editor_.timeline_.timeline_selection;
  selection.keys.clear();
  selection.tracks.clear();
  selection.primary_key.reset();
  selection.clips = {clip};
  editor_.evaluate();
  editor_.push_history("New Action from Range", before);
  return success();
}

ActionResult TimelineCommands::create_action_from_keys(const Uuid& character, std::optional<bool> loop,
                                                       std::string name, Uuid* created_source, Uuid* created_clip) {
  const auto span = animation_character_key_span(editor_.session_.document, character);
  if (!span)
    return failure("This character has no keys outside its Actions. Key one motion, such as a walk cycle, first.");
  if (span->last <= span->first) return failure("This character's keys are all on one frame. Key a motion first.");
  const bool looping = loop.value_or(span->closes);
  // A loop's last key frame is its first again, so the cycle stops just before it.
  const double end = looping ? span->last : span->last + 1.0;
  return create_action_from_range(character, span->first, end, std::move(name), created_source, created_clip, looping);
}

ActionResult TimelineCommands::edit_animation_source(std::optional<Uuid> clip) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing what keys go to");
  const auto* edited = clip ? editor_.session_.document.find_animation_clip(*clip) : nullptr;
  if (clip && !edited) return failure("That clip no longer exists");
  // A retargeted clip's keys belong to the source character, in its own terms.
  if (edited && edited->retarget_map) {
    const auto* map = find_retarget_map(editor_.session_.document, *edited->retarget_map);
    const auto* source = map ? editor_.session_.document.object_of(map->source) : nullptr;
    return failure("This clip plays " + (source && !source->name.empty() ? source->name : std::string("another character")) +
                   "'s motion through a Retarget Map. Edit Source on a clip of that character.");
  }
  auto& timeline = editor_.timeline_;
  if (timeline.source_clip == clip) return success();
  timeline.source_clip = std::move(clip);
  // Key selections name tracks of the context being left.
  timeline.timeline_selection.keys.clear();
  timeline.timeline_selection.tracks.clear();
  timeline.timeline_selection.primary_key.reset();
  if (timeline.source_clip) timeline.timeline_selection.clips = {*timeline.source_clip};
  editor_.sync_animation_layer_view();
  editor_.evaluate();
  return success();
}

ActionResult TimelineCommands::set_animation_clip_timings(const std::vector<std::pair<Uuid, AnimationClipTiming>>& edits) {
  if (editor_.session_.transaction) return failure("Finish the active edit before retiming a clip");
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.set_animation_clip_timings(edits); !refusal.empty())
    return failure(std::move(refusal));
  editor_.evaluate();
  editor_.push_history("Clip Timing", before);
  return success();
}

ActionResult TimelineCommands::stream_animation_clip_timings(
    const std::vector<std::pair<Uuid, AnimationClipTiming>>& edits) {
  if (!editor_.session_.transaction) return failure("Clip dragging requires an active transaction");
  if (auto refusal = editor_.session_.document.set_animation_clip_timings(edits); !refusal.empty())
    return failure(std::move(refusal));
  editor_.session_.transaction->position_feedback_excluded = true;
  editor_.evaluate();
  return success();
}

ActionResult TimelineCommands::set_animation_clip_blend(const std::vector<Uuid>& clips, std::optional<double> blend_in,
                                                       std::optional<double> blend_out) {
  if (clips.empty()) return failure("Select a clip first");
  for (const auto value : {blend_in, blend_out})
    if (value && (!std::isfinite(*value) || *value < 0.0)) return failure("Blend lengths are zero or more frames");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const auto& timeline = editor_.timeline_;
  for (const auto& id : clips) {
    const auto* clip = candidate.find_animation_clip(id);
    if (!clip) return failure("That clip no longer exists");
    for (const auto& [value, property] : {std::pair{blend_in, kAnimationClipBlendIn}, std::pair{blend_out, kAnimationClipBlendOut}}) {
      if (!value) continue;
      // A keyed setting, or Auto Key, keys at the playhead; otherwise the authored value changes.
      const auto* track = candidate.find_base_animation_track(id, property);
      const bool keyed = track ? track->enabled : timeline.auto_key;
      const auto* current = candidate.find_animation_clip(id);
      const bool done = keyed
          ? candidate.upsert_base_animation_key(id, std::string(property), timeline.current_frame, *value,
                                                timeline.default_interpolation).has_value()
          : candidate.set_animation_clip_blend(id, property == kAnimationClipBlendIn ? *value : current->blend_in,
                                               property == kAnimationClipBlendOut ? *value : current->blend_out);
      if (!done) return failure("The clip's blend could not be set");
    }
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Clip Blend", before);
  return success();
}

ActionResult TimelineCommands::split_animation_clips(const std::vector<Uuid>& clips, double frame) {
  if (editor_.session_.transaction) return failure("Finish the active edit before splitting a clip");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::vector<Uuid> pieces;
  for (const auto& id : clips) {
    const auto* clip = candidate.find_animation_clip(id);
    if (!clip || frame <= clip->start || frame >= clip->end) continue;
    Uuid right;
    if (auto refusal = candidate.split_animation_clip(id, frame, &right); !refusal.empty()) return failure(std::move(refusal));
    pieces.push_back(right);
  }
  if (pieces.empty()) return failure("Move the playhead inside a selected clip to split it there");
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection.clips = std::move(pieces);
  editor_.evaluate();
  editor_.push_history("Split Clip", before);
  return success();
}

ActionResult TimelineCommands::duplicate_animation_clips(const std::vector<Uuid>& clips, std::optional<double> offset,
                                                         std::vector<Uuid>* created) {
  const bool streaming = editor_.session_.transaction.has_value();
  const auto before = editor_.snapshot();
  std::vector<Uuid> copies;
  if (auto refusal = editor_.session_.document.duplicate_animation_clips(clips, offset, &copies); !refusal.empty())
    return failure(std::move(refusal));
  editor_.timeline_.timeline_selection.clips = copies;
  if (created) *created = std::move(copies);
  editor_.evaluate();
  if (!streaming) editor_.push_history(clips.size() == 1 ? "Duplicate Clip" : "Duplicate Clips", before);
  return success();
}

ActionResult TimelineCommands::make_animation_clips_unique(const std::vector<Uuid>& clips) {
  if (editor_.session_.transaction) return failure("Finish the active edit before making a clip unique");
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.make_animation_clips_unique(clips); !refusal.empty())
    return failure(std::move(refusal));
  editor_.evaluate();
  editor_.push_history("Make Clip Unique", before);
  return success();
}

ActionResult TimelineCommands::place_animation_source(const Uuid& source, std::optional<Uuid> layer, double start,
                                                      Uuid* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before placing a clip");
  const auto before = editor_.snapshot();
  Uuid clip;
  if (auto refusal = editor_.session_.document.place_animation_source(source, layer, start, &clip); !refusal.empty())
    return failure(std::move(refusal));
  if (created) *created = clip;
  editor_.timeline_.timeline_selection.clips = {clip};
  editor_.evaluate();
  editor_.push_history("Place Clip", before);
  return success();
}

ActionResult TimelineCommands::apply_animation_source(const Uuid& source, const Uuid& root, std::optional<Uuid> layer,
                                                      std::optional<double> start,
                                                      const std::vector<AnimationClipBinding>& chosen,
                                                      std::optional<RootMotion> root_motion,
                                                      std::optional<Uuid> retarget_map, Uuid* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before applying a clip");
  if (start && !std::isfinite(*start)) return failure("That start frame is not valid.");
  const auto before = editor_.snapshot();
  Uuid clip;
  auto& document = editor_.session_.document;
  if (auto refusal = document.apply_animation_source(source, root, layer, start.value_or(editor_.timeline_.current_frame),
                                                     chosen, root_motion, retarget_map, &clip);
      !refusal.empty())
    return failure(std::move(refusal));
  if (created) *created = clip;
  editor_.timeline_.timeline_selection.clips = {clip};
  editor_.evaluate();
  editor_.push_history("Apply Clip", before);
  return success();
}

ActionResult TimelineCommands::select_animation_clips(std::vector<Uuid> clips) {
  for (const auto& clip : clips)
    if (!editor_.session_.document.find_animation_clip(clip)) return failure("That clip no longer exists");
  editor_.timeline_.timeline_selection.clips = std::move(clips);
  return success();
}

std::vector<Uuid> TimelineCommands::selected_animation_clips() const {
  return editor_.timeline_.timeline_selection.clips;
}

std::optional<Uuid> TimelineCommands::source_edit_clip() const noexcept { return editor_.timeline_.source_clip; }

}  // namespace vecto::core
