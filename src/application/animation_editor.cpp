#include "vecto/application/authored_color_edit.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/solid_color.hpp"
#include "vecto/core/solid_intent.hpp"
#include "displayed_owner_inputs.hpp"
#include "layer_3d_authoring.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/text_typography_edit.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/camera_intent.hpp"
#include "../evaluation/animation_time_dependencies.hpp"
#include "../document/tracking_authored_properties.hpp"
#include "swatch_color_routing.hpp"
#include "spectral_refraction_editing.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {
ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

bool contains(const std::vector<Uuid>& values, const Uuid& value) noexcept {
  return std::ranges::find(values, value) != values.end();
}
bool contains(const std::vector<TrackKeyRef>& values,
              const TrackKeyRef& value) noexcept {
  return std::ranges::find(values, value) != values.end();
}
}  // namespace

#include "component_animation_editor.inc"
#include "timeline_clipboard_editor.inc"
#include "color_exposure_editor.inc"

std::int32_t TimelineCommands::current_frame() const noexcept { return editor_.timeline_.current_frame; }
std::int32_t TimelineCommands::current_edit_frame() const noexcept {
  // The source frame the scene frame samples, as drawings and keys play it.
  return static_cast<std::int32_t>(std::floor(
      animation_clip_edit_frame(editor_.session_.document, editor_.timeline_.current_frame) + 1e-9));
}
std::int32_t TimelineCommands::scene_frame_for_edit(std::int32_t frame) const noexcept {
  const auto& timeline = active_timeline();
  const double scene = animation_clip_scene_frame_for_edit(editor_.session_.document, frame,
                                                           editor_.timeline_.current_frame);
  return static_cast<std::int32_t>(std::clamp<double>(std::round(scene), timeline.playback_start,
                                                      timeline.playback_end));
}
ActionResult TimelineCommands::set_current_edit_frame(std::int32_t frame, bool interactive) {
  return set_current_frame(scene_frame_for_edit(frame), interactive);
}
void EvaluationCommands::set_playback_view(std::string signature) {
  if (editor_.evaluation_.set_playback_view(std::move(signature))) editor_.evaluate();
}
const TimelineIntent& TimelineCommands::active_timeline() const noexcept {
  return editor_.session_.document.timeline(editor_.session_.active_artboard_id);
}
bool TimelineCommands::playing() const noexcept { return editor_.timeline_.playing; }
bool TimelineCommands::loop_playback() const noexcept { return editor_.timeline_.loop_playback; }
bool TimelineCommands::auto_key() const noexcept { return editor_.timeline_.auto_key; }
AnimationInterpolation TimelineCommands::default_interpolation() const noexcept {
  return editor_.timeline_.default_interpolation;
}
TimelineFilter TimelineCommands::timeline_filter() const noexcept { return editor_.timeline_.timeline_filter; }
const TimelineSelection& TimelineCommands::timeline_selection() const noexcept {
  return editor_.timeline_.timeline_selection;
}

std::vector<const AnimationTrack*> TimelineCommands::visible_animation_tracks() const {
  std::vector<const AnimationTrack*> result;
  // Edit Source shows only the edited clip's source tracks, on the clip's own frames, as a
  // precomp's timeline shows only its contents.
  if (const auto* clip = animation_clip_source_edit(editor_.session_.document)) {
    if (const auto* source = editor_.session_.document.find_animation_source(clip->source))
      for (const auto& track : source->tracks) result.push_back(&track);
    return result;
  }
  const auto& document = editor_.session_.document;
  const auto& active_artboard = editor_.session_.active_artboard_id;
  const bool whole_document = editor_.timeline_.timeline_filter == TimelineFilter::document;

  // The panels ask for this list several times per refresh. Both sets are built at
  // most once per call: walking the artboard for every track owner, and scanning the
  // selection for every owner, made the list quadratic in large documents.
  std::optional<std::unordered_set<Uuid>> artboard_nodes;
  const auto belongs_to_active_artboard = [&](const Uuid& owner) {
    if (owner == active_artboard) return true;
    if (!artboard_nodes) {
      artboard_nodes.emplace();
      const auto* artboard = document.find_artboard(active_artboard);
      std::vector<Uuid> pending;
      if (artboard) pending = artboard->children;
      while (!pending.empty()) {
        const auto node = pending.back();
        pending.pop_back();
        if (!artboard_nodes->insert(node).second) continue;
        if (const auto* children = document.children_of(node))
          pending.insert(pending.end(), children->begin(), children->end());
      }
    }
    return artboard_nodes->contains(owner);
  };

  std::optional<std::unordered_set<Uuid>> selected_nodes;
  const auto selected = [&](const Uuid& owner) {
    if (!selected_nodes)
      selected_nodes.emplace(editor_.session_.selection.ordered.begin(), editor_.session_.selection.ordered.end());
    return selected_nodes->contains(owner);
  };

  // Base tracks, then every visible layer's. The record target only decides where edits go.
  for (const auto& track : document.base_animation_tracks()) {
    // A layer's own controls are listed with the layer below.
    if (animation_layer_control_property(track.property)) continue;
    for (const auto& owner : animation_affected_owners(document, track.owner)) {
      const bool listed = whole_document || owner == active_artboard || selected(owner);
      if (listed && belongs_to_active_artboard(owner)) {
        result.push_back(&track);
        break;
      }
    }
  }
  for (const auto* layer : visible_animation_layers()) {
    for (const auto property : {kAnimationLayerWeight, kAnimationLayerEnabled, kAnimationLayerBlend})
      if (const auto* track = editor_.session_.document.find_base_animation_track(layer->id, property))
        result.push_back(track);
    for (const auto& track : layer->tracks) result.push_back(&track);
  }
  return result;
}

ActionResult TimelineCommands::set_current_frame(std::int32_t frame, bool interactive) {
  if (editor_.tools_.drawing_plane && (editor_.session_.transaction || editor_.tools_.pencil_stroke || editor_.tools_.pen_session || editor_.session_.text_edit))
    return failure("Finish drawing on the perspective plane before changing time");
  if (frame < active_timeline().playback_start ||
      frame > active_timeline().playback_end)
    return failure("frame is outside the inclusive playback range");
  editor_.motion.end_motion_audition();
  // Scrubbing is continuous input: it posts its evaluation instead of waiting for it.
  std::optional<EvaluationSession::ContinuousInput> scrubbing;
  if (interactive) scrubbing.emplace(editor_.evaluation_);
  // Interactive scrubs reuse background-prepared frames. A document without keys
  // or clocks is one static span: keep its exact scene instead of republishing it.
  if (interactive && editor_.evaluation_.settings().quality != EvaluationQuality::interactive &&
      (std::ranges::any_of(editor_.session_.document.container_animation_tracks(), [](const auto& track) {
         return track.enabled && !track.keys.empty();
       }) || playback_has_time_dependencies(editor_.session_.document)))
    editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.timeline_.current_frame = frame;
  editor_.timeline_.timeline_selection.visibility_frame.reset();
  editor_.drawing_layers.follow_drawing_selection();
  editor_.evaluate();
  return success();
}

ActionResult TimelineCommands::step_frame(std::int32_t delta) {
  const auto next = static_cast<std::int64_t>(editor_.timeline_.current_frame) + delta;
  return set_current_frame(static_cast<std::int32_t>(std::clamp<std::int64_t>(
      next, active_timeline().playback_start,
      active_timeline().playback_end)));
}

std::optional<std::int32_t> TimelineCommands::key_frame(std::int32_t direction) const {
  if (direction == 0) return std::nullopt;
  std::optional<double> destination;
  for (const auto* track : visible_animation_tracks()) {
    for (const auto& key : track->keys) {
      if ((direction < 0 && key.frame >= editor_.timeline_.current_frame) ||
          (direction > 0 && key.frame <= editor_.timeline_.current_frame))
        continue;
      if (!destination || (direction < 0 ? key.frame > *destination
                                        : key.frame < *destination))
        destination = key.frame;
    }
  }
  if (!destination) return std::nullopt;
  // Transport remains frame-quantized; exact subframe diamonds are selected in
  // the graph/compact strip. Move toward the containing frame without getting stuck.
  const auto frame = static_cast<std::int32_t>(direction < 0 ? std::floor(*destination) : std::ceil(*destination));
  return std::clamp(frame, active_timeline().playback_start, active_timeline().playback_end);
}

ActionResult TimelineCommands::step_to_key(std::int32_t direction) {
  if (direction == 0) return success();
  const auto frame = key_frame(direction);
  if (!frame) return failure(direction < 0 ? "no previous key" : "no next key");
  return set_current_frame(*frame);
}

ActionResult TimelineCommands::set_playing(bool value) {
  if (value && editor_.tools_.drawing_plane && (editor_.session_.transaction || editor_.tools_.pencil_stroke || editor_.tools_.pen_session || editor_.session_.text_edit))
    return failure("Finish drawing on the perspective plane before playback");
  editor_.motion.end_motion_audition();
  editor_.timeline_.playing = value;
  editor_.timeline_.playback_direction = 1;
  editor_.timeline_.playback_stop_frame.reset();
  editor_.evaluation_.set_quality(value ? EvaluationQuality::interactive
                               : EvaluationQuality::preview);
  if (!value) editor_.evaluation_.defer_playback_retention();
  editor_.evaluate();
  return success(value ? "playing" : "paused at exact frame");
}

ActionResult TimelineCommands::play(std::int32_t direction, std::optional<std::int32_t> stop_frame) {
  if (direction == 0) return failure("playback direction must be forward or reverse");
  const auto& timeline = active_timeline();
  if (stop_frame) stop_frame = std::clamp(*stop_frame, timeline.playback_start, timeline.playback_end);
  auto result = set_playing(true);
  if (!result.ok) return result;
  editor_.timeline_.playback_direction = direction < 0 ? -1 : 1;
  editor_.timeline_.playback_stop_frame = stop_frame;
  return result;
}

std::int32_t TimelineCommands::playback_direction() const noexcept {
  return editor_.timeline_.playback_direction;
}

ActionResult TimelineCommands::audition_frames(std::int32_t first, std::int32_t end) {
  if (end <= first) return {false, "Nothing to audition"};
  if (editor_.timeline_.playing) return {false, "Pause playback to audition"};
  const double fps = active_timeline().fps;
  auto& audition = editor_.timeline_.audio_audition;
  audition = {first / fps, (std::int64_t(end) - first) / fps, audition.serial + 1};
  return success();
}
const AudioAudition& TimelineCommands::audio_audition() const noexcept { return editor_.timeline_.audio_audition; }

ActionResult TimelineCommands::set_loop_playback(bool value) noexcept {
  editor_.timeline_.loop_playback = value;
  return success();
}
ActionResult TimelineCommands::set_auto_key(bool value) noexcept {
  if (value && editor_.session_.transaction) editor_.session_.transaction->position_feedback_excluded = true;
  editor_.timeline_.auto_key = value;
  return success();
}
ActionResult TimelineCommands::set_default_interpolation(
    AnimationInterpolation value) noexcept {
  editor_.timeline_.default_interpolation = value;
  return success();
}
ActionResult TimelineCommands::set_timeline_filter(TimelineFilter value) noexcept {
  editor_.timeline_.timeline_filter = value;
  return success();
}

PlaybackFrameKey TimelineCommands::playback_context() const { return editor_.evaluation_.evaluator().playback_context(); }
std::shared_ptr<PlaybackSession> TimelineCommands::playback_session() const {
  return editor_.evaluation_.evaluator().playback_session();
}
void TimelineCommands::cache_playback_range(std::int32_t first, std::int32_t last) {
  PlaybackCache::instance().set_playback_range(playback_session(), first, last);
  editor_.evaluation_.evaluator().cache_playback_range(editor_.session_.document, first, last, editor_.session_.active_artboard_id);
}
void TimelineCommands::cancel_playback_caching() { editor_.evaluation_.evaluator().cancel_playback_caching(); }
void TimelineCommands::set_playback_range_scale(std::optional<double> scale) {
  editor_.evaluation_.evaluator().set_playback_range_scale(scale);
}
void TimelineCommands::service_playback_cache(std::int32_t first, std::int32_t last) {
  editor_.evaluation_.evaluator().service_playback_cache(editor_.session_.document, first, last,
      editor_.session_.active_artboard_id, playing());
}

ActionResult TimelineCommands::advance_playback(std::uint32_t frames) {
  if (!editor_.timeline_.playing) return failure("playback is paused");
  if (editor_.tools_.drawing_plane && (editor_.session_.transaction || editor_.tools_.pencil_stroke || editor_.tools_.pen_session || editor_.session_.text_edit))
    return success(); // Keep the sampled authoring frame fixed until the gesture ends.
  // Playback is continuous input: it posts each frame instead of waiting for it.
  const EvaluationSession::ContinuousInput playing(editor_.evaluation_);
  // A simulated frame is shown before the clock advances: hold while the evaluation thread still
  // produces it. Otherwise a busy thread drops frames, as a slow synchronous evaluation did.
  const auto& shown = editor_.evaluation_.frame();
  const bool simulated = shown.physics_pending || shown.physics_definitions;
  if (simulated && editor_.evaluation_.producing()) return success();
  // Finish and publish this physics frame before advancing its clock. A busy
  // worker must not chase an endlessly moving target while the canvas freezes.
  if (simulated && editor_.evaluation_.evaluator().physics_pending()) {
    editor_.evaluate();
    if (editor_.evaluation_.producing() || editor_.evaluation_.evaluator().physics_pending()) return success();
    // The simulation paces this playback: never skip frames it has not shown.
    frames = std::min<std::uint32_t>(frames, 1);
  }
  // Real-time catch-up may drop only frames whose simulation already exists;
  // otherwise the solver would compute them unseen and the playhead would jump.
  const std::int32_t direction = editor_.timeline_.playback_direction < 0 ? -1 : 1;
  for (std::uint32_t k = 1; simulated && k < frames; ++k)
    if (!editor_.evaluation_.evaluator().physics_cached(double(editor_.timeline_.current_frame) + double(direction) * k)) {
      frames = 1;
      break;
    }
  const auto timeline = editor_.timeline_.preview_playback ? preview_timeline() : active_timeline();
  const auto length = static_cast<std::uint64_t>(
      static_cast<std::int64_t>(timeline.playback_end) -
      timeline.playback_start + 1);
  const auto step = static_cast<std::int64_t>(direction) * static_cast<std::int64_t>(frames);
  auto next = static_cast<std::int64_t>(std::clamp(editor_.timeline_.current_frame, timeline.playback_start, timeline.playback_end)) + step;
  const auto finish = [&](std::int64_t frame) {
    next = frame;
    editor_.timeline_.playing = false;
    editor_.timeline_.playback_stop_frame.reset();
    editor_.evaluation_.set_quality(EvaluationQuality::preview);
    editor_.evaluation_.defer_playback_retention();
  };
  const auto stop = editor_.timeline_.playback_stop_frame;
  if (stop && (direction > 0 ? next >= *stop : next <= *stop)) {
    finish(*stop);
  } else if (next > timeline.playback_end || next < timeline.playback_start) {
    if (editor_.timeline_.loop_playback) {
      const auto length_frames = static_cast<std::int64_t>(length);
      const auto offset = ((next - timeline.playback_start) % length_frames + length_frames) % length_frames;
      next = timeline.playback_start + offset;
    } else {
      finish(direction > 0 ? timeline.playback_end : timeline.playback_start);
    }
  }
  editor_.timeline_.current_frame = static_cast<std::int32_t>(next);
  editor_.evaluate();
  return success();
}

TimelineIntent TimelineCommands::preview_timeline() const noexcept {
  const auto scene = active_timeline();
  if (editor_.timeline_.preview_artboard != editor_.session_.active_artboard_id || !editor_.timeline_.preview_range) return scene;
  return {scene.fps, std::clamp(editor_.timeline_.preview_range->playback_start, scene.playback_start, scene.playback_end),
      std::clamp(editor_.timeline_.preview_range->playback_end, scene.playback_start, scene.playback_end)};
}
ActionResult TimelineCommands::set_preview_range(std::int32_t start, std::int32_t end) {
  const auto& scene = active_timeline();
  if (start > end || start < scene.playback_start || end > scene.playback_end)
    return failure("Preview range must lie inside the scene range");
  editor_.timeline_.preview_artboard = editor_.session_.active_artboard_id;
  editor_.timeline_.preview_range = TimelineIntent{scene.fps, start, end};
  return success();
}
ActionResult TimelineCommands::set_preview_playback(bool enabled) noexcept {
  editor_.timeline_.preview_playback = enabled; return success();
}
bool TimelineCommands::preview_playback() const noexcept { return editor_.timeline_.preview_playback; }

ActionResult TimelineCommands::select_timeline_keys(const std::vector<TrackKeyRef>& refs,
                                                    const std::vector<DrawingExposureRef>& exposures) {
  if (editor_.session_.transaction) return failure("Finish the active gesture first");
  for (const auto& ref : refs) {
    const auto* track = editor_.session_.document.find_container_animation_track(ref.track);
    // The active artboard's own tracks (Physics World) are listed without selecting
    // an object, like their single-key selection (CORE-079).
    const auto selectable = [&] {
      if (track->owner == editor_.session_.active_artboard_id) return true;
      return std::ranges::any_of(animation_affected_owners(editor_.session_.document, track->owner),
          [&](const Uuid& owner) { return contains(editor_.session_.selection.ordered, owner); });
    };
    if (!track || !selectable() ||
        std::ranges::find(track->keys, ref.key, &AnimationKey::id) == track->keys.end())
      return failure("Select keys belonging to the selected objects");
  }
  editor_.timeline_.timeline_selection.keys.clear();
  editor_.timeline_.timeline_selection.exposures.clear();
  for (const auto& exposure : exposures) {
    const auto result = editor_.drawing_layers.select_drawing_exposure(exposure, SelectionGesture::add);
    if (!result.ok) { editor_.timeline_.timeline_selection.exposures.clear(); return result; }
  }
  for (const auto& ref : refs)
    if (!contains(editor_.timeline_.timeline_selection.keys, ref)) editor_.timeline_.timeline_selection.keys.push_back(ref);
  for (const auto& ref : refs)
    if (!contains(editor_.timeline_.timeline_selection.tracks, ref.track)) editor_.timeline_.timeline_selection.tracks.push_back(ref.track);
  editor_.timeline_.timeline_selection.primary_key = refs.empty() ? std::nullopt : std::optional{refs.back()};
  return success();
}

ActionResult TimelineCommands::edit_timeline(double fps, std::int32_t start,
                                             std::int32_t end, std::optional<double> shutter_angle) {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  const auto before = editor_.snapshot();
  const auto revision = editor_.session_.document.mutation_revision();
  if (!editor_.session_.document.set_artboard_timeline(editor_.session_.active_artboard_id, fps, start, end, shutter_angle))
    return failure("FPS must be finite and positive and range start must not exceed end");
  const auto frame = std::clamp(editor_.timeline_.current_frame, start, end);
  // An unchanged timeline (a field committing the value it shows, e.g. after Escape) adds no undo step.
  if (editor_.session_.document.mutation_revision() == revision && frame == editor_.timeline_.current_frame) return success();
  editor_.timeline_.current_frame = frame;
  editor_.evaluate();
  editor_.push_history("Edit Timeline", before);
  return success();
}

std::vector<Uuid> PropertyCommands::animation_property_targets(std::string_view property) const {
  // Physics world gravity and walls key the active artboard.
  const bool world = property == "physics.world.gravity_x" || property == "physics.world.gravity_y" ||
      property.starts_with("physics.world.wall_");
  auto targets = world ? std::vector<Uuid>{editor_.session_.active_artboard_id} : editor_.inspected_targets(property);
  if (property.starts_with("perspective.")) targets = editor_.eligible_targets(property, targets);
  if (mask_object_property(property)) {
    // Linked Masks key their master's shared settings once.
    targets = editor_.eligible_targets(property, targets);
    for (std::size_t i = targets.size(); i-- > 1;)
      if (std::find(targets.begin(), targets.begin() + std::ptrdiff_t(i), targets[i]) != targets.begin() + std::ptrdiff_t(i))
        targets.erase(targets.begin() + std::ptrdiff_t(i));
  }
  std::erase_if(targets, [&](const auto& id) {
    if(soft_body_number(property)) {
      const auto* body=editor_.session_.document.physics.rigid_body(id);
      if(!body||body->collision_shape!=CollisionShapeMode::soft_body)return true;
    }
    if (property == "physics.gravity_scale") {
      const auto* body = editor_.session_.document.physics.rigid_body(id);
      if (!body || body->mode != RigidBodyMode::dynamic) return true;
    }
    if (const auto* board = editor_.session_.document.find_artboard(id))
      return board->locks.contains(LockScope::full_branch) || board->locks.contains(LockScope::transform);
    // A Motion Tracker's fixed transform refuses only transform keys; its Basic properties stay keyable.
    if (editor_.session_.document.motion_tracking.find(id))
      return editor_.session_.document.effective_lock(id, LockScope::full_branch) ||
             property.starts_with("transform.") || property == kSpatialEnabled;
    return editor_.session_.document.effective_lock(id, LockScope::full_branch) ||
           (animatable_property_type(editor_.session_.document,id,property) != AnimationValueType::color &&
            editor_.session_.document.effective_lock(id, LockScope::transform));
  });
  return targets;
}

ActionResult TimelineCommands::add_or_update_key(std::string_view property) {
  return add_or_update_keys({std::string(property)});
}

ActionResult TimelineCommands::add_or_update_keys(
    const std::vector<std::string>& properties) {
  if (std::ranges::any_of(properties, [&](const auto& p) { return editor_.view_property(p); }))
    return editor_.view_key_command(properties, ComponentKeyCommand::set);
  if (!properties.empty() && std::ranges::all_of(properties, [](const auto& p) { return text_typography_property(p); })) {
    std::vector<AnimationPropertyAddress> addresses;
    for (const auto& property : properties) {
      auto next = text_typography_addresses(editor_, property);
      addresses.insert(addresses.end(), next.begin(), next.end());
    }
    return component_animation_command(addresses, ComponentKeyCommand::set);
  }
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  if (properties.empty()) return failure("select at least one property group");
  const auto before = editor_.snapshot();
  // Keying an artboard's physics world creates its default settings first.
  if (std::ranges::any_of(properties, [](const auto& p) { return p.starts_with("physics.world."); }))
    if (const auto world = editor_.physics.physics_world_or_default(editor_.session_.active_artboard_id);
        world && !editor_.session_.document.physics.physics_world(world->artboard))
      (void)editor_.session_.document.physics.set_physics_world(*world);
  std::size_t eligible{};
  std::string skipped;
  for (const auto& property : properties) {
    for (const auto& owner : editor_.properties.animation_property_targets(property)) {
      const auto type = animatable_property_type(editor_.session_.document, owner, property);
      if (!type) continue;
      // Set Key sends every checked group. With a layer selected it keys only what the layer holds
      // and skips the rest, so a Scale key never lands in Base by accident.
      if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, owner, property); !refusal.empty()) {
        if (skipped.empty()) skipped = std::move(refusal);
        continue;
      }
      if (const auto* track = editor_.session_.document.find_container_animation_track(owner, property);
          track && track->enabled && track->value_type == AnimationValueType::number &&
          track->keys.size() >= 2 && editor_.timeline_.current_frame > track->keys.front().frame &&
          editor_.timeline_.current_frame < track->keys.back().frame &&
          std::ranges::find(track->keys, editor_.timeline_.current_frame, &AnimationKey::frame) == track->keys.end()) {
        if (!editor_.session_.document.insert_animation_key_preserving_curve(track->id, editor_.timeline_.current_frame)) {
          editor_.restore(before); return failure("curve insertion failed atomically");
        }
        ++eligible; continue;
      }
      auto value = animation_base_value(editor_.session_.document, owner, property);
      if (const auto* track = editor_.session_.document.find_container_animation_track(owner, property))
        if (const auto sampled = sample_track(*track, editor_.timeline_.current_frame)) value = sampled;
      // A layer key solves for its target, so keying here must target the value on screen.
      if (const auto* layer = editor_.session_.document.animation_layer_record_target(owner, property)) {
        auto refusal = animation_layer_record_refusal(editor_.session_.document, *layer, owner, property,
                                                      editor_.timeline_.current_frame);
        if (!refusal.empty()) {
          editor_.restore(before);
          return failure(std::move(refusal));
        }
        if (const auto composed = composed_channel_value(editor_.session_.document, owner, property, editor_.timeline_.current_frame))
          value = *composed;
      }
      if (!value || !editor_.session_.document.upsert_animation_key(
              owner, property, editor_.timeline_.current_frame, *value,
              continuous_animation_type(*type) ? editor_.timeline_.default_interpolation
                                                  : AnimationInterpolation::step)) {
        editor_.restore(before);
        return failure("key creation failed atomically");
      }
      ++eligible;
    }
  }
  if (eligible == 0) return failure(skipped.empty() ? "no selected target supports these animation properties" : skipped);
  editor_.evaluate();
  editor_.push_history("Add/Update Keys", before);
  return success(std::to_string(eligible) + " eligible target(s) keyed");
}

ActionResult TimelineCommands::set_color_animation_hue_route(std::string_view property, ColorHueRoute route) {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  const auto before = editor_.snapshot();
  bool changed{};
  for (const auto& owner : editor_.properties.animation_property_targets(property)) {
    if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, owner, property); !refusal.empty())
      return failure(std::move(refusal));
    const auto* track = editor_.session_.document.find_container_animation_track(owner,property);
    if (!track || track->value_type != AnimationValueType::color) continue;
    if (!editor_.session_.document.set_animation_color_hue_route(track->id,route)) {
      editor_.restore(before); return failure("color hue route edit failed atomically");
    }
    changed = true;
  }
  if (!changed) return failure("set a color key before choosing its hue route");
  editor_.evaluate(); editor_.push_history("Color Animation Hue Route",before);
  return success();
}

ActionResult TimelineCommands::clear_key(std::string_view property) {
  if (editor_.view_property(property)) return editor_.view_key_command({std::string(property)}, ComponentKeyCommand::clear_key);
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  std::vector<TrackKeyRef> keys;
  for (const auto& owner : editor_.properties.animation_property_targets(property)) {
    if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, owner, property); !refusal.empty())
      return failure(std::move(refusal));
    const auto* track = editor_.session_.document.find_container_animation_track(owner, property);
    if (!track) continue;
    const auto key = std::ranges::find(track->keys, editor_.timeline_.current_frame,
                                       &AnimationKey::frame);
    if (key != track->keys.end()) keys.push_back({track->id, key->id});
  }
  if (keys.empty()) return failure("there is no key at the current frame");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.delete_animation_keys(keys)) return failure("key deletion failed");
  editor_.evaluate();
  editor_.push_history("Clear Key", before);
  return success();
}

ActionResult TimelineCommands::clear_animation_tracks(std::string_view property) {
  if (editor_.view_property(property)) return editor_.view_key_command({std::string(property)}, ComponentKeyCommand::clear_track);
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  std::vector<Uuid> tracks;
  for (const auto& owner : editor_.properties.animation_property_targets(property)) {
    if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, owner, property); !refusal.empty())
      return failure(std::move(refusal));
    if (const auto* track = editor_.session_.document.find_container_animation_track(owner, property))
      tracks.push_back(track->id);
  }
  if (tracks.empty()) return failure("there is no track to clear");
  const auto before = editor_.snapshot();
  for (const auto& track : tracks)
    if (!editor_.session_.document.delete_animation_track(track)) {
      editor_.restore(before);
      return failure("track deletion failed atomically");
    }
  for (const auto& track : tracks) {
    std::erase(editor_.timeline_.timeline_selection.tracks, track);
    std::erase_if(editor_.timeline_.timeline_selection.keys,
                  [&](const TrackKeyRef& key) { return key.track == track; });
  }
  if (editor_.timeline_.timeline_selection.primary_key &&
      !editor_.session_.document.find_container_animation_track(editor_.timeline_.timeline_selection.primary_key->track))
    editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.evaluate();
  editor_.push_history("Clear Animation Track", before);
  return success();
}

ActionResult TimelineCommands::copy_animation_track(std::string_view property) {
  const auto targets = editor_.properties.animation_property_targets(property);
  if (targets.empty()) return failure("copying a track requires an eligible target");
  const auto owner = property.starts_with("physics.world.") ? editor_.session_.active_artboard_id : editor_.session_.selection.primary.value_or(targets.front());
  const auto* track = editor_.session_.document.find_container_animation_track(owner, property);
  if (!track) return failure("there is no track to copy");
  editor_.timeline_.animation_track_clipboard = *track;
  return success("animation track copied");
}

ActionResult TimelineCommands::paste_animation_track(std::string_view property) {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  if (!editor_.timeline_.animation_track_clipboard) return failure("the animation track clipboard is empty");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::vector<Uuid> owners;
  for (const auto& owner : editor_.properties.animation_property_targets(property)) {
    const auto type = animatable_property_type(candidate, owner, property);
    if (!type || *type != editor_.timeline_.animation_track_clipboard->value_type) continue;
    if (!candidate.paste_animation_track(*editor_.timeline_.animation_track_clipboard, {owner, std::string(property)}))
      return failure("track paste failed atomically");
    owners.push_back(owner);
  }
  const auto pasted = owners.size();
  if (pasted == 0) return failure("no selected target accepts the copied track");
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, owners);
  if (const auto result = Layer3DAuthoring(editor_.hierarchy).apply(candidate, normalization); !result.ok) return result;
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  std::erase_if(editor_.timeline_.timeline_selection.tracks, [&](const Uuid& id) { return !editor_.session_.document.find_container_animation_track(id); });
  std::erase_if(editor_.timeline_.timeline_selection.keys, [&](const TrackKeyRef& ref) {
    const auto* track = editor_.session_.document.find_container_animation_track(ref.track);
    return !track || std::ranges::find(track->keys, ref.key, &AnimationKey::id) == track->keys.end();
  });
  if (editor_.timeline_.timeline_selection.primary_key && !contains(editor_.timeline_.timeline_selection.keys, *editor_.timeline_.timeline_selection.primary_key))
    editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.evaluate();
  editor_.push_history("Paste Animation Track", before);
  return success(std::to_string(pasted) + " track(s) pasted");
}

ActionResult TimelineCommands::delete_animation_track(const Uuid& track) {
  return delete_animation_tracks({track});
}

ActionResult TimelineCommands::finish_frame_scrub() {
  editor_.evaluation_.set_quality(editor_.timeline_.playing ? EvaluationQuality::interactive : EvaluationQuality::preview);
  if (!editor_.timeline_.playing) editor_.evaluation_.defer_playback_retention();
  editor_.evaluate();
  return success();
}

ActionResult TimelineCommands::delete_animation_tracks(const std::vector<Uuid>& tracks) {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  if (tracks.empty()) return failure("select tracks to delete");
  std::vector<Uuid> unique;
  for (const auto& id : tracks) {
    const auto* t = editor_.session_.document.find_container_animation_track(id);
    if (!t) return failure("track does not exist");
    if (const auto* locked = timeline_key_lock_text(editor_.session_.document, {t->owner, t->property}))
      return failure(locked);
    if (!contains(unique, id)) unique.push_back(id);
  }
  const auto before = editor_.snapshot();
  for (const auto& id : unique) {
    if (!editor_.session_.document.delete_animation_track(id)) {
      editor_.restore(before);
      return failure("track deletion failed");
    }
  }
  std::erase_if(editor_.timeline_.timeline_selection.tracks,
                [&](const auto& id) { return contains(unique, id); });
  std::erase_if(editor_.timeline_.timeline_selection.keys,
                [&](const auto& key) { return contains(unique, key.track); });
  if (editor_.timeline_.timeline_selection.primary_key && contains(unique, editor_.timeline_.timeline_selection.primary_key->track))
    editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.timeline_.timeline_selection.inspect_tracks = !editor_.timeline_.timeline_selection.tracks.empty();
  editor_.evaluate();
  editor_.push_history(unique.size() == 1 ? "Delete Track" : "Delete Tracks", before);
  return success();
}

ActionResult TimelineCommands::set_animation_track_enabled(const Uuid& track,
                                                           bool enabled) {
  const auto* color_track = editor_.session_.document.find_container_animation_track(track);
  if (color_track) {
    if (const auto* locked = timeline_key_lock_text(editor_.session_.document, {color_track->owner, color_track->property}))
      return failure(locked);
  }
  if (editor_.session_.transaction && (!color_track || (color_track->value_type != AnimationValueType::color &&
      !parse_color_component_property(color_track->property)) ||
      !animation_component_editable(editor_.session_.document, {color_track->owner, color_track->property})))
    return failure("finish the active transaction first");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.set_animation_track_enabled(track, enabled))
    return failure("track does not exist");
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history(enabled ? "Enable Track" : "Disable Track", before);
  return success();
}

ActionResult TimelineCommands::select_timeline_track(const Uuid& id,
                                                     SelectionGesture gesture) {
  const auto* track = editor_.session_.document.find_container_animation_track(id);
  if (!track) return failure("track does not exist");
  const auto owners=animation_affected_owners(editor_.session_.document,track->owner);
  // SWATCH-001: an animated swatch with no users is edited from the Swatches row.
  const bool unused_swatch = owners.empty() && (editor_.session_.document.swatches.find_swatch(track->owner) || editor_.session_.document.surface_materials.find(track->owner));
  if (owners.empty() && !unused_swatch) return failure("track has no live owner");
  // Artboard-owned tracks (path tracer settings, physics world) select no object.
  const bool artboard_owned = editor_.session_.document.find_artboard(track->owner) != nullptr;
  auto before = editor_.snapshot(true);
  if (!unused_swatch && !artboard_owned && std::ranges::none_of(owners,[&](const Uuid& id){return contains(editor_.session_.selection.ordered,id);})) {
    const auto local = std::ranges::find_if(owners, [&](const Uuid& owner_id) {
      const auto* board = editor_.session_.document.owning_artboard(owner_id);
      return board && board->id == editor_.session_.active_artboard_id;
    });
    const auto owner=local==owners.end() ? owners.front() : *local;
    auto objects = gesture == SelectionGesture::replace ? std::vector<Uuid>{} : editor_.session_.selection.ordered;
    objects.push_back(owner);
    const auto selected = editor_.session.set_selection(std::move(objects), owner, false);
    if (!selected.ok) return selected;
  }
  if (gesture == SelectionGesture::replace) editor_.timeline_.timeline_selection = {{id}, {}, {}, false, {}, {}};
  else if (gesture == SelectionGesture::toggle) {
    if (contains(editor_.timeline_.timeline_selection.tracks, id)) std::erase(editor_.timeline_.timeline_selection.tracks, id);
    else editor_.timeline_.timeline_selection.tracks.push_back(id);
  } else if (!contains(editor_.timeline_.timeline_selection.tracks, id))
    editor_.timeline_.timeline_selection.tracks.push_back(id);
  editor_.timeline_.timeline_selection.inspect_tracks = !editor_.timeline_.timeline_selection.tracks.empty();
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  editor_.push_selection_history(std::move(before));
  return success();
}

ActionResult TimelineCommands::select_timeline_tracks(const std::vector<Uuid>& ids) {
  std::vector<Uuid> tracks, owners;
  bool retain_objects = ids.empty();
  for (const auto& id : ids) {
    const auto* track = editor_.session_.document.find_container_animation_track(id);
    if (!track) return failure("track does not exist");
    const auto affected = animation_affected_owners(editor_.session_.document, track->owner);
    if (affected.empty() && !editor_.session_.document.swatches.find_swatch(track->owner) && !editor_.session_.document.surface_materials.find(track->owner)) return failure("track has no live owner");
    if (!contains(tracks, id)) tracks.push_back(id);
    // Unused swatches (Swatches row) and artboard-owned tracks select no object.
    if (affected.empty() || editor_.session_.document.find_artboard(track->owner)) { retain_objects = true; continue; }
    if (std::ranges::any_of(affected, [&](const auto& owner) { return contains(editor_.session_.selection.ordered, owner); })) {
      retain_objects = true;
      continue;
    }
    const auto local = std::ranges::find_if(affected, [&](const auto& owner) {
      const auto* board = editor_.session_.document.owning_artboard(owner);
      return board && board->id == editor_.session_.active_artboard_id;
    });
    const auto owner = local == affected.end() ? affected.front() : *local;
    if (!contains(owners, owner)) owners.push_back(owner);
  }
  auto before = editor_.snapshot(true);
  auto objects = retain_objects ? editor_.session_.selection.ordered : std::vector<Uuid>{};
  for (const auto& owner : owners) if (!contains(objects, owner)) objects.push_back(owner);
  if (objects != editor_.session_.selection.ordered) {
    const auto result = editor_.session.set_selection(std::move(objects), std::nullopt, false);
    if (!result.ok) return result;
  }
  editor_.timeline_.timeline_selection = {std::move(tracks), {}, {}, !ids.empty(), {}, {}};
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  editor_.push_selection_history(std::move(before));
  return success();
}

ActionResult TimelineCommands::select_timeline_key(TrackKeyRef ref,
                                                   SelectionGesture gesture) {
  const auto* track = editor_.session_.document.find_container_animation_track(ref.track);
  if (!track || std::ranges::find(track->keys, ref.key, &AnimationKey::id) ==
                    track->keys.end())
    return failure("key does not exist");
  const auto owner_selected = select_timeline_track(ref.track, SelectionGesture::add);
  if (!owner_selected.ok) return owner_selected;
  if (gesture == SelectionGesture::replace) {
    editor_.timeline_.timeline_selection.keys = {ref};
    editor_.timeline_.timeline_selection.exposures.clear();
  }
  else if (gesture == SelectionGesture::toggle) {
    if (contains(editor_.timeline_.timeline_selection.keys, ref)) std::erase(editor_.timeline_.timeline_selection.keys, ref);
    else editor_.timeline_.timeline_selection.keys.push_back(ref);
  } else if (!contains(editor_.timeline_.timeline_selection.keys, ref))
    editor_.timeline_.timeline_selection.keys.push_back(ref);
  editor_.timeline_.timeline_selection.primary_key = contains(editor_.timeline_.timeline_selection.keys, ref)
      ? std::optional{ref} : editor_.timeline_.timeline_selection.keys.empty()
      ? std::nullopt : std::optional{editor_.timeline_.timeline_selection.keys.back()};
  return success();
}

ActionResult TimelineCommands::move_selected_keys(std::int32_t delta, bool duplicate) {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  if (editor_.timeline_.timeline_selection.keys.empty() && editor_.timeline_.timeline_selection.exposures.empty()) return failure("select keys first");
  std::vector<KeyMove> moves;
  for (const auto& ref : editor_.timeline_.timeline_selection.keys) {
    const auto* track = editor_.session_.document.find_container_animation_track(ref.track);
    const auto key = track ? std::ranges::find(track->keys, ref.key,
                                               &AnimationKey::id)
                           : std::vector<AnimationKey>::const_iterator{};
    if (!track || key == track->keys.end()) return failure("selected key is missing");
    if (const auto* locked = timeline_key_lock_text(editor_.session_.document, {track->owner, track->property}))
      return failure(locked);
    // Document key-time validation is independent of the transport range.
    moves.push_back({ref, key->frame + delta});
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::vector<TrackKeyRef> resulting;
  if (!moves.empty() && !candidate.move_animation_keys(moves, duplicate, &resulting))
    return failure("key move failed atomically");
  std::string refusal;
  const auto exposures = editor_.drawing_layers.place_selected_exposures(candidate, editor_.session_.document, editor_.timeline_.timeline_selection.exposures,
                                                  delta, false, duplicate, &refusal);
  if (!exposures) return failure(refusal.empty() ? std::string("The exposures cannot move there") : refusal);
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection.exposures = *exposures;
  editor_.timeline_.timeline_selection.keys = resulting;
  editor_.timeline_.timeline_selection.primary_key = resulting.empty()
      ? std::nullopt : std::optional<TrackKeyRef>{resulting.back()};
  editor_.evaluate();
  editor_.push_history(duplicate ? "Duplicate Keys" : "Move Keys", before);
  return success();
}

ActionResult TimelineCommands::delete_selected_keys() {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  if (editor_.timeline_.timeline_selection.keys.empty() && editor_.timeline_.timeline_selection.exposures.empty()) return failure("select keys first");
  for (const auto& ref : editor_.timeline_.timeline_selection.keys) {
    const auto* t = editor_.session_.document.find_container_animation_track(ref.track);
    if (!t) continue;
    if (const auto* locked = timeline_key_lock_text(editor_.session_.document, {t->owner, t->property}))
      return failure(locked);
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  if (!editor_.timeline_.timeline_selection.keys.empty() && !candidate.delete_animation_keys(editor_.timeline_.timeline_selection.keys))
    return failure("key deletion failed atomically");
  // Removing an exposure leaves a gap; the drawing itself stays.
  for (const auto& ref : editor_.timeline_.timeline_selection.exposures) {
    auto sheet = drawing_sheet_for_edit(candidate, ref.layer);
    const auto index = sheet ? drawing_exposure_at(*sheet, ref.start) : std::nullopt;
    if (!index || sheet->exposures[*index].start != ref.start ||
        candidate.effective_lock(ref.layer, LockScope::hierarchy) || candidate.effective_lock(ref.layer, LockScope::full_branch))
      return failure("The exposures cannot be removed");
    const auto end = sheet->exposures[*index].end;
    // Deleting key cel B removes the tween into it as well.
    drop_drawing_tween_into(*sheet, ref.start);
    remove_drawing_exposure(*sheet, ref.start, end);
    if (auto refusal = candidate.set_drawing_sheet(ref.layer, std::move(*sheet)); !refusal.empty())
      return failure(std::move(refusal));
  }
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection.exposures.clear();
  editor_.timeline_.timeline_selection.keys.clear();
  editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.evaluate();
  editor_.push_history("Delete Keys", before);
  return success();
}

ActionResult TimelineCommands::set_selected_key_interpolation(
    AnimationInterpolation interpolation) {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  if (editor_.timeline_.timeline_selection.keys.empty()) return failure("select keys first");
  for (const auto& ref : editor_.timeline_.timeline_selection.keys) {
    const auto* t = editor_.session_.document.find_container_animation_track(ref.track);
    if (!t) continue;
    if (const auto* locked = timeline_key_lock_text(editor_.session_.document, {t->owner, t->property}))
      return failure(locked);
  }
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.set_animation_key_interpolation(editor_.timeline_.timeline_selection.keys,
                                                  interpolation))
    return failure("interpolation edit failed atomically");
  editor_.evaluate();
  editor_.push_history("Set Key Interpolation", before);
  return success();
}

}  // namespace vecto::core
