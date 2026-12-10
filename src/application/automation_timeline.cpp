#include "automation_effect_fields.hpp"
#include "automation_timeline_edits.hpp"
#include "automation_timeline_events.hpp"  // GAME-031
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/automation_timeline.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/game_character_intent.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

// API-016: the timeline state, a describe of the tracks affecting explicit targets, transport, timeline
// settings and explicit-frame keys (docs/slices/API-016-timeline.md). Key, track and clipboard commands
// on explicit keys/tracks are in automation_timeline_edits.cpp.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
LifecycleRefusal range(std::string message) { return {"out_of_range", std::move(message)}; }
// GAME-046 (approved answer A2): Actions belong to a defined character's root, as Game Export does.
LifecycleRefusal undefined_character() { return {"invalid_target", std::string(kGameExportNeedsCharacter)}; }

// A key value in the address's animation type: integers must be whole; numbers accept integers.
std::optional<AnimationValue> typed_value(const AnimationValue& value, AnimationValueType type) {
  switch (type) {
    case AnimationValueType::number:
      if (const auto* i = std::get_if<std::int64_t>(&value)) return static_cast<double>(*i);
      if (std::holds_alternative<double>(value)) return value;
      return std::nullopt;
    case AnimationValueType::integer:
      if (std::holds_alternative<std::int64_t>(value)) return value;
      if (const auto* n = std::get_if<double>(&value); n && std::isfinite(*n) && std::floor(*n) == *n && std::abs(*n) < 9e15)
        return static_cast<std::int64_t>(*n);
      return std::nullopt;
    case AnimationValueType::boolean: if (std::holds_alternative<bool>(value)) return value; return std::nullopt;
    case AnimationValueType::text: if (std::holds_alternative<std::string>(value)) return value; return std::nullopt;
    case AnimationValueType::color: if (std::holds_alternative<Color>(value)) return value; return std::nullopt;
    case AnimationValueType::reference: case AnimationValueType::optional_reference: return std::nullopt;
  }
  return std::nullopt;
}

// A Show drawing key's value: the id of one of the Drawing Layer's drawings, or "" for Follow Timing
// (the Show Drawing row's choices). Anything else has no value.
std::optional<AnimationValue> show_drawing_value(const Document& document, const Uuid& layer,
                                                 const AnimationValue& value) {
  const auto* id = std::get_if<std::string>(&value);
  const auto* group = document.find_group(layer);
  if (!id || !group || !group->drawing_sheet) return std::nullopt;
  if (id->empty()) return value;
  const auto* children = document.children_of(layer);
  if (!children || std::ranges::none_of(*children, [&](const Uuid& child) { return child.text() == *id; }))
    return std::nullopt;
  return value;
}

// The shared catalog's range of a number property, and the FX field table's for FX parameters.
std::optional<std::string> range_code(std::string_view property, const AnimationValue& value) {
  const auto* number = std::get_if<double>(&value);
  if (!number) return std::nullopt;
  if (const auto* definition = find_property_definition(property)) {
    if (*number < definition->minimum || *number > definition->maximum) return "out_of_range";
    if (!definition->options.empty() && std::ranges::none_of(definition->options, [&](const PropertyChoice& choice) {
          return static_cast<double>(choice.index) == *number; }))
      return "out_of_range";
    return std::nullopt;
  }
  if (property.starts_with("effect.")) {
    const auto dot = property.find('.', 7);
    if (dot == std::string_view::npos) return std::nullopt;
    const auto field = property.substr(dot + 1);
    if (!effect_field_editable(field)) return std::nullopt;
    EffectProperties patch;
    if (auto refusal = write_effect_field(patch, field, value)) return refusal->code;
  }
  return std::nullopt;
}
}  // namespace

TimelineStatus AutomationCommands::timeline_status() const {
  TimelineStatus status;
  status.state = state();
  if (!editor_.session_.document_open) { status.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return status; }
  const auto& timeline = editor_.timeline_;
  status.frame = timeline.current_frame;
  status.playing = timeline.playing;
  status.loop = timeline.loop_playback;
  status.auto_key = timeline.auto_key;
  status.preview_enabled = timeline.preview_playback;
  status.default_interpolation = timeline.default_interpolation;
  status.scene = editor_.timeline.active_timeline();
  status.preview = editor_.timeline.preview_timeline();
  status.selected_keys = timeline.timeline_selection.keys.size();
  return status;
}

TimelineDescribeResult AutomationCommands::describe_timeline(std::span<const std::string> targets, std::string_view prefix) const {
  TimelineDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kTimelineTargets || prefix.size() > 256) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets and a prefix of at most 256 bytes"};
    return result;
  }
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& name : targets) {
    const auto found = nodes.find(name);
    if (found == nodes.end()) result.refused.push_back({name, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) result.refused.push_back({name, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "One or more targets cannot be described"};
    return result;
  }
  std::size_t keys{};
  for (const auto& track : document.container_animation_tracks()) {
    if (!track.property.starts_with(prefix)) continue;
    const auto owners = animation_affected_owners(document, track.owner);
    if (std::ranges::none_of(owners, [&](const Uuid& owner) { return std::ranges::find(ids, owner) != ids.end(); })) continue;
    if (result.tracks.size() == kTimelineDescribedTracks) { result.truncated = true; break; }
    const auto described = std::min(track.keys.size(), kTimelineDescribedKeys - keys);
    if (described < track.keys.size()) result.truncated = true;
    keys += described;
    result.tracks.push_back({&track, described});
  }
  return result;
}

TimelineEditReceipt AutomationCommands::edit_timeline(const AutomationState& expected, const TimelineEditRequest& request) {
  auto& session = editor_.session_;
  TimelineEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    if (receipt.refusal) { receipt.keys.clear(); receipt.tracks.clear(); }
    receipt.state = state();
    return receipt;
  };
  const auto kind = request.kind;
  if (kind <= TimelineEditKind::stop) {
    // The frame moves while playing; transport binds the document, its history and the artboard.
    if (auto refusal = lifecycle_precondition(expected)) return finish(std::move(refusal));
    if (expected.artboard != session.active_artboard_id)
      return finish(LifecycleRefusal{"stale_context", "The active artboard changed"});
  } else if (auto refusal = edit_precondition(expected)) {
    return finish(std::move(refusal));
  }
  const auto history = session.history_revision;
  const auto& scene = editor_.timeline.active_timeline();
  auto& timeline = editor_.timeline;
  ActionResult result{true, {}};
  const auto layer_id = [&]() -> std::optional<Uuid> {
    return request.layer.empty() ? std::nullopt : std::optional{Uuid{request.layer}};
  };
  // Settings edit every listed layer in one step; `layer` alone is a list of one.
  const auto layer_ids = [&] {
    std::vector<Uuid> ids;
    if (!request.layer.empty()) ids.emplace_back(request.layer);
    for (const auto& id : request.layers) ids.emplace_back(id);
    return ids;
  };
  const auto clip_ids = [&] {
    std::vector<Uuid> ids;
    if (!request.clip.empty()) ids.emplace_back(request.clip);
    for (const auto& id : request.clips) ids.emplace_back(id);
    return ids;
  };
  switch (kind) {
    case TimelineEditKind::clip_create: {
      std::vector<Uuid> objects;
      for (const auto& id : request.clip_objects) objects.emplace_back(id);
      Uuid created;
      result = timeline.create_animation_clip(objects, &created);
      if (result.ok) receipt.clips = {created};
      break;
    }
    case TimelineEditKind::clip_flatten: result = timeline.flatten_animation_clips(clip_ids()); break;
    case TimelineEditKind::clip_delete: result = timeline.delete_animation_clips(clip_ids()); break;
    case TimelineEditKind::clip_rename: {
      if (!request.clip_source.empty()) {
        if (!session.document.find_animation_source(Uuid{request.clip_source}))
          return finish(invalid("No clip source has that ID"));
        result = timeline.rename_animation_source(Uuid{request.clip_source}, request.clip_name);
        break;
      }
      const auto* clip = session.document.find_animation_clip(Uuid{request.clip});
      if (!clip) return finish(invalid("No clip has that ID"));
      result = timeline.rename_animation_source(clip->source, request.clip_name);
      break;
    }
    // Actions (GAME-003): the same commands the Actions list runs.
    case TimelineEditKind::clip_assign:
    case TimelineEditKind::clip_set_loop: {
      std::vector<Uuid> sources;
      if (!request.clip_source.empty()) sources.emplace_back(request.clip_source);
      for (const auto& id : request.clip_sources) sources.emplace_back(id);
      for (const auto& id : sources)
        if (!session.document.find_animation_source(id)) return finish(invalid("No clip source has the ID " + id.text()));
      if (kind == TimelineEditKind::clip_set_loop) {
        result = timeline.set_animation_sources_loop(sources, request.clip_loop);
        break;
      }
      if (!request.clip_character.empty() && !session.document.object_of(Uuid{request.clip_character}))
        return finish(invalid("No object has the character ID " + request.clip_character));
      if (!request.clip_character.empty() && !session.document.characters.find(Uuid{request.clip_character}))
        return finish(undefined_character());  // GAME-046
      result = timeline.assign_animation_sources(sources, request.clip_character.empty()
          ? std::nullopt : std::optional{Uuid{request.clip_character}});
      break;
    }
    case TimelineEditKind::clip_create_from_range: {
      if (!session.document.object_of(Uuid{request.clip_character}))
        return finish(invalid("No object has the character ID " + request.clip_character));
      if (!session.document.characters.find(Uuid{request.clip_character}))
        return finish(undefined_character());  // GAME-046
      Uuid source;
      Uuid clip;
      result = request.clip_from_keys
          ? timeline.create_action_from_keys(Uuid{request.clip_character}, request.clip_new_loop, request.clip_name,
                                             &source, &clip)
          : timeline.create_action_from_range(Uuid{request.clip_character}, request.clip_range_start,
                                              request.clip_range_end, request.clip_name, &source, &clip,
                                              request.clip_new_loop);
      if (result.ok) {
        receipt.clips = {clip};
        receipt.sources = {source};
      }
      break;
    }
    // Events of an Action (GAME-031): the same commands the event list runs.
    case TimelineEditKind::event_add:
    case TimelineEditKind::event_edit:
    case TimelineEditKind::event_delete:
    case TimelineEditKind::event_from_markers:
      result = edit_timeline_events(editor_, request, receipt);
      if (receipt.refusal) return finish(std::move(receipt.refusal));
      break;
    case TimelineEditKind::clip_edit_source:
      result = timeline.edit_animation_source(request.clip.empty() ? std::nullopt : std::optional{Uuid{request.clip}});
      break;
    case TimelineEditKind::clip_timing: {
      std::vector<std::pair<Uuid, AnimationClipTiming>> edits;
      for (const auto& id : clip_ids()) {
        const auto* clip = session.document.find_animation_clip(id);
        if (!clip) return finish(invalid("No clip has the ID " + id.text()));
        auto timing = animation_clip_timing(*clip);
        if (request.clip_move) timing = animation_clip_moved(timing, *request.clip_move);
        if (request.clip_stretch) {
          if (!std::isfinite(*request.clip_stretch) || *request.clip_stretch <= 0)
            return finish(range("Stretch is a positive factor"));
          timing = animation_clip_stretched(timing, *request.clip_stretch);
        }
        if (request.clip_start) timing.start = *request.clip_start;
        if (request.clip_end) timing.end = *request.clip_end;
        if (request.clip_cycle_length) {
          if (timing.cycle_length <= 0 || !std::isfinite(*request.clip_cycle_length) || *request.clip_cycle_length <= 0)
            return finish(range("Cycle length is positive, and a single-key clip has none"));
          timing = animation_clip_stretched(timing, *request.clip_cycle_length / timing.cycle_length);
        }
        if (request.clip_repeat) timing = animation_clip_repeated(timing, *request.clip_repeat);
        if (request.clip_before) timing.before = *request.clip_before;
        if (request.clip_after) timing.after = *request.clip_after;
        edits.emplace_back(id, timing);
      }
      const bool retimed = request.clip_move || request.clip_stretch || request.clip_start || request.clip_end ||
          request.clip_cycle_length || request.clip_repeat || request.clip_before || request.clip_after;
      const bool blended = request.clip_blend_in || request.clip_blend_out;
      if (!retimed && !blended) return finish(invalid("Name a timing to change"));
      if (retimed && blended) return finish(invalid("Change timing and blend in separate calls"));
      if (retimed) result = timeline.set_animation_clip_timings(edits);
      else result = timeline.set_animation_clip_blend(clip_ids(), request.clip_blend_in, request.clip_blend_out);
      break;
    }
    case TimelineEditKind::clip_split: {
      const auto before_clips = session.document.animation_clips().size();
      result = timeline.split_animation_clips(clip_ids(), request.clip_frame.value_or(timeline.current_frame()));
      if (result.ok)
        for (std::size_t i = before_clips; i < session.document.animation_clips().size(); ++i)
          receipt.clips.push_back(session.document.animation_clips()[i].id);
      break;
    }
    case TimelineEditKind::clip_duplicate:
      result = timeline.duplicate_animation_clips(clip_ids(), request.clip_offset, &receipt.clips);
      break;
    case TimelineEditKind::clip_make_unique: result = timeline.make_animation_clips_unique(clip_ids()); break;
    case TimelineEditKind::clip_place: {
      Uuid created;
      result = timeline.place_animation_source(Uuid{request.clip_source},
          request.clip_layer.empty() ? std::nullopt : std::optional{Uuid{request.clip_layer}},
          request.clip_frame.value_or(timeline.current_frame()), &created);
      if (result.ok) receipt.clips = {created};
      break;
    }
    case TimelineEditKind::clip_apply: {
      Uuid created;
      result = timeline.apply_animation_source(Uuid{request.clip_source}, Uuid{request.clip_root},
          request.clip_layer.empty() ? std::nullopt : std::optional{Uuid{request.clip_layer}}, request.clip_frame,
          request.clip_chosen, request.clip_root_motion,
          request.clip_retarget_map.empty() ? std::nullopt : std::optional{Uuid{request.clip_retarget_map}}, &created);
      if (result.ok) receipt.clips = {created};
      break;
    }
    case TimelineEditKind::clip_root_motion:
      result = timeline.set_animation_clip_root_motion(clip_ids(), request.clip_root_motion);
      break;
    case TimelineEditKind::layer_add: {
      Uuid created;
      result = timeline.add_animation_layer(Uuid{request.layer_root}, request.layer_name, &created);
      if (result.ok) receipt.layer = created;
      break;
    }
    case TimelineEditKind::layer_delete: result = timeline.delete_animation_layer(layer_ids()); break;
    case TimelineEditKind::layer_rename: result = timeline.rename_animation_layer(Uuid{request.layer}, request.layer_name); break;
    case TimelineEditKind::layer_weight: result = timeline.set_animation_layer_weight(layer_ids(), request.layer_weight); break;
    case TimelineEditKind::layer_enabled: result = timeline.set_animation_layer_enabled(layer_ids(), request.enabled); break;
    case TimelineEditKind::layer_blend: result = timeline.set_animation_layer_blend(layer_ids(), request.layer_blend); break;
    case TimelineEditKind::layer_mask: result = timeline.set_animation_layer_mask(Uuid{request.layer}, request.layer_mask); break;
    case TimelineEditKind::layer_move: result = timeline.move_animation_layer(Uuid{request.layer}, request.layer_direction); break;
    case TimelineEditKind::layer_merge: result = timeline.merge_animation_layer_down(Uuid{request.layer}); break;
    case TimelineEditKind::layer_record: result = timeline.set_record_layer(layer_id()); break;
    case TimelineEditKind::layer_solo: result = timeline.set_solo_layer(layer_id()); break;
    case TimelineEditKind::layer_zero: result = timeline.zero_animation_layer_key(layer_ids()); break;
    case TimelineEditKind::seek:
      if (request.frame < scene.playback_start || request.frame > scene.playback_end)
        return finish(range("The frame lies outside the scene range"));
      result = timeline.set_current_frame(request.frame);
      break;
    case TimelineEditKind::play: result = timeline.set_playing(true); break;
    case TimelineEditKind::stop: result = timeline.set_playing(false); break;
    case TimelineEditKind::range: {
      const double fps = request.fps.value_or(scene.fps);
      if (!std::isfinite(fps) || fps <= 0 || fps > 1000) return finish(range("FPS must be finite, positive and at most 1000"));
      if (request.start > request.end) return finish(range("The range start must not exceed its end"));
      if (request.shutter_angle && (!std::isfinite(*request.shutter_angle) || *request.shutter_angle < 0 ||
                                    *request.shutter_angle > 720))
        return finish(range("The shutter angle lies between 0 and 720 degrees"));
      result = timeline.edit_timeline(fps, request.start, request.end, request.shutter_angle);
      break;
    }
    case TimelineEditKind::auto_key: result = timeline.set_auto_key(request.enabled); break;
    case TimelineEditKind::interpolation: result = timeline.set_default_interpolation(request.interpolation); break;
    case TimelineEditKind::loop: result = timeline.set_loop_playback(request.enabled); break;
    case TimelineEditKind::preview:
      if (request.has_range) {
        if (request.start > request.end || request.start < scene.playback_start || request.end > scene.playback_end)
          return finish(range("The preview range must lie inside the scene range"));
        result = timeline.set_preview_range(request.start, request.end);
        if (!result.ok) break;
      }
      result = timeline.set_preview_playback(request.enabled);
      break;
    case TimelineEditKind::render_range_from_preview: result = editor_.artboards.set_render_range_to_preview(); break;
    case TimelineEditKind::key_set: {
      if (request.values.empty() || request.values.size() > kTimelineKeyValues)
        return finish(LifecycleRefusal{"limit_exceeded", "Set 1 to 64 keys"});
      const auto& document = session.document;
      std::unordered_map<std::string_view, Uuid> owners;  // objects, artboards and Style definitions
      for (const auto& id : document.visible_order()) owners.emplace(id.text(), id);
      for (const auto& board : document.artboards()) owners.emplace(board.id.text(), board.id);
      for (const auto& layer : document.animation_layers()) owners.emplace(layer.id.text(), layer.id);
      for (const auto& clip : document.animation_clips()) owners.emplace(clip.id.text(), clip.id);
      for (const auto& definition : document.appearance.style_definitions()) owners.emplace(definition.id.text(), definition.id);
      struct Planned final { Uuid owner; AnimationValue value; AnimationInterpolation interpolation; };
      std::vector<Planned> planned;
      for (std::size_t i = 0; i < request.values.size(); ++i) {
        const auto& key = request.values[i];
        const auto refuse = [&](std::string code) { receipt.refused.push_back({key.owner, key.property, std::move(code)}); };
        const auto found = owners.find(key.owner);
        if (found == owners.end()) { refuse("not_found"); continue; }
        if (!std::isfinite(key.frame) || std::abs(key.frame) > 1e9) { refuse("out_of_range"); continue; }
        const auto& owner = found->second;
        const auto type = animatable_property_type(document, owner, key.property);
        if (!type) { refuse("not_animatable"); continue; }
        // Show drawing is the one reference a script keys: a drawing of the layer, or "" for Follow Timing.
        const bool show_drawing = key.property == kDrawingShow;
        if (!show_drawing &&
            (*type == AnimationValueType::reference || *type == AnimationValueType::optional_reference)) {
          refuse("unsupported_value"); continue;
        }
        if (!animation_component_editable(document, {owner, key.property})) { refuse("not_editable"); continue; }
        if (const auto* track = document.find_container_animation_track(owner, key.property); track && !track->enabled) {
          refuse("track_disabled"); continue;
        }
        auto value = show_drawing ? show_drawing_value(document, owner, key.value) : typed_value(key.value, *type);
        if (show_drawing && !std::holds_alternative<std::string>(key.value)) { refuse("invalid_type"); continue; }
        if (show_drawing && !value) { refuse("out_of_range"); continue; }
        if (!value) { refuse("invalid_type"); continue; }
        if (auto code = range_code(key.property, *value)) { refuse(std::move(*code)); continue; }
        for (std::size_t j = 0; j < i; ++j)
          if (request.values[j].owner == key.owner && request.values[j].property == key.property && request.values[j].frame == key.frame)
            return finish(invalid("A key is listed twice"));
        planned.push_back({owner, std::move(*value), key.interpolation.value_or(editor_.timeline_.default_interpolation)});
      }
      if (!receipt.refused.empty())
        return finish(LifecycleRefusal{"refused_targets", "One or more keys cannot be set; nothing changed"});
      // Explicit-frame keys never move the playhead and never touch base intent (API-004's key step).
      const auto before = editor_.snapshot();
      auto candidate = document;
      for (std::size_t i = 0; i < planned.size(); ++i) {
        const auto& key = request.values[i];
        // An explicit layer records through it for this key, whatever the session's target is.
        auto view = candidate.animation_layer_view();
        const auto session_view = view;
        if (!key.layer.empty()) {
          const auto* layer = candidate.find_animation_layer(Uuid{key.layer});
          if (!layer) return finish(LifecycleRefusal{"not_found", "That animation layer does not exist"});
          // An explicit layer that cannot hold this channel is refused, never sent to Base.
          if (auto refusal = animation_layer_channel_refusal(candidate, *layer, planned[i].owner, key.property); !refusal.empty())
            return finish(LifecycleRefusal{"refused_targets", std::move(refusal)});
          view.record = layer->id;
          candidate.set_animation_layer_view(view);
        }
        if (auto refusal = selected_layer_edit_refusal(candidate, planned[i].owner, key.property, key.frame); !refusal.empty())
          return finish(LifecycleRefusal{"refused_targets", std::move(refusal)});
        const auto ref = candidate.upsert_animation_key(planned[i].owner, key.property, key.frame, planned[i].value,
                                                        planned[i].interpolation);
        candidate.set_animation_layer_view(session_view);
        if (!ref) return finish(LifecycleRefusal{"operation_failed", "Key value was refused: " + key.property});
        receipt.keys.push_back(*ref);
      }
      if (candidate != document) {
        session.document = std::move(candidate);
        editor_.evaluate();
        editor_.push_history("Set Keys", before);
      }
      break;
    }
    default:
      edit_timeline_context(editor_, request, receipt);
      if (receipt.refusal) return finish(std::move(receipt.refusal));
      break;
  }
  if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
