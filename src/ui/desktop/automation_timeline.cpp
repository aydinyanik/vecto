#include "automation_timeline.hpp"
#include "automation_appearance.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/animation_clip_binding.hpp"
#include "vecto/core/automation_drawings.hpp"
#include "vecto/core/automation_timeline.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kTransportKinds{"seek", "play", "stop"};
constexpr std::array kSettingsKinds{"range", "auto_key", "interpolation", "loop", "preview",
                                    "render_range_from_preview"};
constexpr std::array kKeyKinds{"set", "delete", "move", "interpolation", "tangents", "retime"};
constexpr std::array kTrackKinds{"enable", "delete", "settings", "paste"};
constexpr std::array kTangentModes{"automatic", "unified", "broken"};
constexpr std::array kLayerKinds{"add", "delete", "rename", "weight", "enabled", "record", "solo", "zero",
                                 "blend", "mask", "move", "merge"};
constexpr std::array kLayerFamilies{"position", "rotation", "scale"};
constexpr std::array kClipKinds{"create", "flatten", "delete", "rename", "edit_source", "timing", "split", "duplicate",
                                "make_unique", "place", "apply", "root_motion", "assign", "set_loop",
                                "create_from_range",
                                // GAME-031: events of an Action
                                "add_event", "edit_event", "delete_event", "events_from_markers"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
bool flag(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean value");
  return o.value(key).toBool();
}
std::int32_t integer(const QJsonObject& o, const QString& key) {
  const auto v = number(o, key);
  if (std::floor(v) != v || v < std::numeric_limits<std::int32_t>::min() || v > std::numeric_limits<std::int32_t>::max())
    throw Error("invalid_request", "Expected a 32-bit integer");
  return static_cast<std::int32_t>(v);
}
std::optional<double> optional_number(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  return number(o, key);
}
AnimationInterpolation interpolation(const QJsonObject& o, const QString& key) {
  const auto parsed = parse_animation_interpolation(string(o, key, 16).toStdString());
  if (!parsed) throw Error("invalid_request", "Interpolation is step, linear or spline");
  return *parsed;
}
std::optional<AnimationExtrapolation> extrapolation(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  const auto parsed = parse_animation_extrapolation(string(o, key, 32).toStdString());
  if (!parsed) throw Error("invalid_request", "Extrapolation is hold, continue, repeat, offset_repeat or oscillate");
  return parsed;
}
std::optional<std::uint32_t> repetitions(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  const auto v = integer(o, key);
  if (v < 0 || v > 1000000) throw Error("invalid_request", "Repetitions are 0 (unlimited) to 1000000");
  return static_cast<std::uint32_t>(v);
}
QJsonArray array(const QJsonObject& o, const QString& key, qsizetype limit) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array");
  const auto items = o.value(key).toArray();
  if (items.size() > limit)
    throw Error("limit_exceeded", QStringLiteral("%1 holds %2 items; the limit is %3 per call, so send smaller batches")
        .arg(key).arg(items.size()).arg(limit).toUtf8().constData());
  return items;
}
std::vector<std::string> ids(const QJsonObject& o, const QString& key) {
  std::vector<std::string> result;
  if (!present(o, key)) return result;
  for (const auto& item : array(o, key, static_cast<qsizetype>(kTimelineTracks))) {
    if (!item.isString() || item.toString().size() > 128) throw Error("invalid_request", "Expected ID strings");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
// Apply Clip picks: [{slot, target}], each an ID; a slot is picked once.
std::vector<AnimationClipBinding> clip_picks(const QJsonObject& o) {
  std::vector<AnimationClipBinding> result;
  if (!present(o, "chosen")) return result;
  for (const auto& item : array(o, "chosen", static_cast<qsizetype>(kTimelineTracks))) {
    if (!item.isObject()) throw Error("invalid_request", "A pick is {slot, target}");
    const auto pick = item.toObject();
    const auto slot = string(pick, "slot", 128).toStdString();
    const auto target = string(pick, "target", 128).toStdString();
    if (!is_uuid_v7(slot) || !is_uuid_v7(target)) throw Error("invalid_request", "A pick names a slot ID and an object ID");
    if (std::ranges::any_of(result, [&](const AnimationClipBinding& entry) { return entry.slot.text() == slot; }))
      throw Error("invalid_request", "A slot is picked once");
    result.push_back({Uuid{slot}, Uuid{target}});
  }
  return result;
}
// Root Motion: absolute, in_place or relative; absent or null leaves it to the map's default.
std::optional<RootMotion> root_motion(const QJsonObject& o) {
  if (!present(o, "root_motion") || o.value("root_motion").isNull()) return std::nullopt;
  const auto parsed = parse_root_motion(string(o, "root_motion", 32).toStdString());
  if (!parsed) throw Error("invalid_request", "Root Motion is absolute, in_place or relative");
  return parsed;
}
std::vector<TimelineKeyRef> key_refs(const QJsonObject& o) {
  std::vector<TimelineKeyRef> result;
  if (!present(o, "keys")) return result;
  for (const auto& item : array(o, "keys", static_cast<qsizetype>(kTimelineKeyRefs))) {
    if (!item.isObject()) throw Error("invalid_request", "A key reference is {track, key} or {track, frame}");
    const auto ref = item.toObject();
    TimelineKeyRef key{string(ref, "track").toStdString(), {}, std::nullopt};
    if (present(ref, "key") == present(ref, "frame")) throw Error("invalid_request", "Name a key ID or a frame");
    if (present(ref, "key")) key.key = string(ref, "key").toStdString();
    else key.frame = number(ref, "frame");
    result.push_back(std::move(key));
  }
  return result;
}
AnimationValue key_value(const QJsonValue& v) {
  if (v.isBool()) return v.toBool();
  if (v.isDouble() && std::isfinite(v.toDouble())) return v.toDouble();
  if (v.isString() && v.toString().size() <= 4096) return v.toString().toStdString();
  // Typed property-edit values such as {type: boolean, value: true} are not key values.
  if (v.isObject() && v.toObject().value("type").toString() == "color") return protocol_color(v);
  throw Error("invalid_request", "Key values are plain numbers, Booleans or text, or {type: color, encoding, components}");
}
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<qint64>(*i);
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  return value(v);  // colour object
}
QJsonArray refs(const std::vector<TrackKeyRef>& keys) {
  QJsonArray result;
  for (const auto& key : keys) result.append(QJsonObject{{"track", text(key.track.text())}, {"key", text(key.key.text())}});
  return result;
}
template <typename Native>
QJsonObject refused(QJsonObject result, const Native& native) {
  result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
  QJsonArray refused;
  for (const auto& item : native.refused) {
    if (refused.size() == kReceiptRefusals) break;
    QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
    if (!item.property.empty()) entry["property"] = text(item.property);
    refused.append(entry);
  }
  result["refused"] = refused;
  result["refused_count"] = static_cast<int>(native.refused.size());
  return result;
}
QJsonObject timeline_range(const TimelineIntent& t) {
  return {{"fps", t.fps}, {"start", t.playback_start}, {"end", t.playback_end}, {"shutter_angle", t.shutter_angle}};
}
}  // namespace

QJsonObject timeline_status(EditorServices& editor) {
  const auto native = editor.automation.timeline_status();
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    return result;
  }
  result["frame"] = native.frame;
  result["playing"] = native.playing;
  result["loop"] = native.loop;
  result["auto_key"] = native.auto_key;
  result["default_interpolation"] = text(animation_interpolation_name(native.default_interpolation));
  result["scene"] = timeline_range(native.scene);
  auto preview = timeline_range(native.preview);
  preview["enabled"] = native.preview_enabled;
  result["preview"] = preview;
  result["selected_keys"] = static_cast<qint64>(native.selected_keys);
  // The latest published sample, read without waiting for evaluation.
  if (editor.frame.sampled_document()) {
    const auto& scene = editor.frame.scene();
    result["published"] = QJsonObject{{"frame", scene.playback.frame},
        {"pending", scene.document_generation != native.state.revision || scene.playback.frame != native.state.frame}};
  } else {
    result["published"] = QJsonValue();
  }
  // GPU memory pressure: while waiting, cache filling and 3D/particle rendering are paused.
  const auto gpu = vecto::core::GpuMemoryPressure::instance().status();
  result["gpu_memory"] = gpu.known ? QJsonValue(QJsonObject{{"waiting", gpu.waiting}, {"free_bytes", double(gpu.free)},
      {"pause_free_bytes", double(gpu.pause_free)}, {"resume_free_bytes", double(gpu.resume_free)}}) : QJsonValue();
  return result;
}

QJsonObject describe_timeline(EditorServices& editor, const QJsonObject& params) {
  std::vector<std::string> targets;
  for (const auto& item : array(params, "targets", static_cast<qsizetype>(kTimelineTargets))) {
    if (!item.isString()) throw Error("invalid_request", "targets is an array of IDs");
    targets.push_back(item.toString().toStdString());
  }
  const auto prefix = present(params, "prefix") ? string(params, "prefix", 256).toStdString() : std::string{};
  const auto native = editor.automation.describe_timeline(targets, prefix);
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return refused(result, native);
  QJsonArray tracks;
  const auto track_json = [](const AnimationTrack& track, std::size_t described_keys) {
    QJsonArray keys;
    for (std::size_t i = 0; i < described_keys; ++i) {
      const auto& key = track.keys[i];
      const auto& t = key.tangents;
      keys.append(QJsonObject{{"id", text(key.id.text())}, {"frame", key.frame}, {"value", plain(key.value)},
          {"interpolation", text(animation_interpolation_name(key.interpolation))},
          {"tangents", QJsonObject{{"mode", kTangentModes[static_cast<std::size_t>(t.mode)]}, {"incoming", t.incoming},
              {"outgoing", t.outgoing}, {"incoming_weight", t.incoming_weight}, {"outgoing_weight", t.outgoing_weight}}},
          {"procedural", key.procedure.has_value() || key.departure_procedure.has_value()}});
    }
    return QJsonObject{{"id", text(track.id.text())}, {"owner", text(track.owner.text())},
        {"property", text(track.property)}, {"type", text(animation_value_type_name(track.value_type))},
        {"enabled", track.enabled}, {"before", text(animation_extrapolation_name(track.settings.before))},
        {"after", text(animation_extrapolation_name(track.settings.after))},
        {"before_repetitions", static_cast<qint64>(track.settings.before_repetitions)},
        {"after_repetitions", static_cast<qint64>(track.settings.after_repetitions)},
        {"key_count", static_cast<qint64>(track.keys.size())}, {"keys", keys}};
  };
  for (const auto& described : native.tracks) tracks.append(track_json(*described.track, described.described_keys));
  result["tracks"] = tracks;
  // Layers are bounded like tracks: a caller reads one layer's keys through its own request.
  QJsonArray layers;
  const auto& document = editor.session.document();
  const auto layer_listed = [&](const AnimationLayer& layer) {
    return targets.empty() || std::ranges::find(targets, layer.root.text()) != targets.end() ||
        std::ranges::find(targets, layer.id.text()) != targets.end();
  };
  std::size_t described_keys{};
  bool layers_truncated = false;
  for (const auto& layer : document.animation_layers()) {
    if (!layer_listed(layer)) continue;
    QJsonArray layer_tracks;
    for (const auto& track : layer.tracks) {
      const auto keys = std::min(track.keys.size(), kTimelineDescribedKeys - std::min(kTimelineDescribedKeys, described_keys));
      layers_truncated |= keys < track.keys.size();
      described_keys += keys;
      layer_tracks.append(track_json(track, keys));
    }
    QJsonArray mask;
    for (const auto& entry : layer.mask) {
      QJsonArray families;
      for (std::size_t bit = 0; bit < kLayerFamilies.size(); ++bit)
        if (entry.families & (1u << bit)) families.append(kLayerFamilies[bit]);
      mask.append(QJsonObject{{"owner", text(entry.owner.text())}, {"children", entry.children}, {"families", families}});
    }
    const auto order = animation_layer_composition_order(document);
    const auto position = std::ranges::find(order, &layer) - order.begin();
    const auto* merge_target = animation_layer_merge_target(document, layer);
    const auto selected = editor.timeline.selected_animation_layers();
    QJsonArray references;
    for (const auto& reference : layer.references)
      references.append(QJsonObject{{"owner", text(reference.owner.text())}, {"property", text(reference.property)},
                                    {"value", reference.value}});
    layers.append(QJsonObject{{"id", text(layer.id.text())}, {"root", text(layer.root.text())},
        {"name", text(layer.name)}, {"enabled", layer.enabled}, {"weight", layer.weight},
        {"blend", text(animation_layer_blend_name(layer.blend))}, {"order", static_cast<qint64>(position)},
        {"merge_target", merge_target ? QJsonValue(text(merge_target->id.text())) : QJsonValue("base")},
        {"mask", mask}, {"selected", std::ranges::find(selected, layer.id) != selected.end()},
        {"record", editor.timeline.record_layer() == layer.id}, {"solo", editor.timeline.solo_layer() == layer.id},
        {"references", references}, {"tracks", layer_tracks}});
  }
  result["layers"] = layers;
  // Clips and their sources, bounded with the layers' keys. Source tracks are in source frames.
  QJsonArray sources;
  QJsonArray clips;
  const auto clip_listed = [&](const AnimationClip& clip) {
    if (targets.empty()) return true;
    if (std::ranges::find(targets, clip.root.text()) != targets.end() ||
        std::ranges::find(targets, clip.id.text()) != targets.end())
      return true;
    return std::ranges::any_of(clip.bindings, [&](const AnimationClipBinding& binding) {
      return std::ranges::find(targets, binding.target.text()) != targets.end();
    });
  };
  const auto selected_clips = editor.timeline.selected_animation_clips();
  std::vector<Uuid> listed_sources;
  for (const auto& clip : document.animation_clips()) {
    if (!clip_listed(clip)) continue;
    if (std::ranges::find(listed_sources, clip.source) == listed_sources.end()) listed_sources.push_back(clip.source);
    QJsonArray bindings;
    for (const auto& binding : clip.bindings)
      bindings.append(QJsonObject{{"slot", text(binding.slot.text())}, {"target", text(binding.target.text())},
                                  {"missing", !document.contains_node(binding.target)}});
    QJsonArray embedded;
    for (const auto& entry : clip.embedded)
      embedded.append(QJsonObject{{"slot", text(entry.slot.text())}, {"target", text(entry.target.text())}});
    clips.append(QJsonObject{{"id", text(clip.id.text())}, {"source", text(clip.source.text())},
        {"name", text(animation_clip_name(document, clip))},
        {"layer", clip.layer ? QJsonValue(text(clip.layer->text())) : QJsonValue("base")},
        {"root", text(clip.root.text())}, {"bindings", bindings}, {"embedded", embedded},
        {"root_motion", text(root_motion_name(animation_clip_root_motion(document, clip)))},
        {"root_motion_override", clip.root_motion ? QJsonValue(text(root_motion_name(*clip.root_motion))) : QJsonValue()},
        {"retarget_map", clip.retarget_map ? QJsonValue(text(clip.retarget_map->text())) : QJsonValue()},
        {"cycle_start", clip.cycle_start}, {"cycle_end", clip.cycle_end}, {"origin", clip.origin},
        {"cycle_length", clip.cycle_length}, {"start", clip.start}, {"end", clip.end}, {"repeat", clip.repeat},
        {"before", text(animation_clip_policy_name(clip.before))}, {"after", text(animation_clip_policy_name(clip.after))},
        {"blend_in", clip.blend_in}, {"blend_out", clip.blend_out},
        {"overlap_diagnostic", text(animation_clip_overlap_refusal(document, {clip.id}))},
        {"selected", std::ranges::find(selected_clips, clip.id) != selected_clips.end()},
        {"source_open", editor.timeline.source_edit_clip() == clip.id}});
  }
  for (const auto& source : document.animation_sources()) {
    // A source no clip places is listed when the caller asks for everything, or for it by ID.
    const bool asked = std::ranges::find(targets, source.id.text()) != targets.end() ||
        (source.character && std::ranges::find(targets, source.character->text()) != targets.end());
    if (std::ranges::find(listed_sources, source.id) == listed_sources.end() && !targets.empty() && !asked) continue;
    QJsonArray source_tracks;
    for (const auto& track : source.tracks) {
      const auto keys = std::min(track.keys.size(), kTimelineDescribedKeys - std::min(kTimelineDescribedKeys, described_keys));
      layers_truncated |= keys < track.keys.size();
      described_keys += keys;
      source_tracks.append(track_json(track, keys));
    }
    QJsonArray references;
    for (const auto& reference : source.references)
      references.append(QJsonObject{{"owner", text(reference.owner.text())}, {"property", text(reference.property)},
                                    {"value", reference.value}});
    // Drawing Layer exposures in source frames; layer and drawing are binding slots.
    QJsonArray sheets;
    for (const auto& sheet : source.sheets) {
      QJsonArray exposures;
      const auto shown = std::min(sheet.exposures.size(), kDrawingDescribedExposures);
      layers_truncated |= shown < sheet.exposures.size();
      for (std::size_t index = 0; index < shown; ++index) {
        const auto& exposure = sheet.exposures[index];
        QJsonObject entry{{"start", exposure.start}, {"end", exposure.end},
                          {"drawing", exposure.drawing.text().empty() ? QJsonValue() : QJsonValue(text(exposure.drawing.text()))}};
        if (exposure.tween) entry["tween"] = text(exposure.tween->id.text());
        exposures.append(entry);
      }
      sheets.append(QJsonObject{{"layer", text(sheet.layer.text())},
                                {"exposure_count", static_cast<qint64>(sheet.exposures.size())}, {"exposures", exposures}});
    }
    const auto uses = std::ranges::count(document.animation_clips(), source.id, &AnimationClip::source);
    QJsonObject described{{"id", text(source.id.text())}, {"name", text(source.name)},
        {"capture_fps", source.capture_fps}, {"range_start", source.range_start}, {"range_end", source.range_end},
        {"clips", static_cast<qint64>(uses)}, {"references", references}, {"tracks", source_tracks},
        {"sheets", sheets},
        {"character", source.character ? QJsonValue(text(source.character->text())) : QJsonValue()},
        {"loop", source.loop}};
    // GAME-031: the Action's events in source frames; the first 256, `event_count` says how many.
    QJsonArray events;
    const auto shown_events = std::min<std::size_t>(source.events.size(), 256);
    layers_truncated |= shown_events < source.events.size();
    described["event_count"] = static_cast<qint64>(source.events.size());
    for (std::size_t index = 0; index < shown_events; ++index) {
      const auto& event = source.events[index];
      events.append(QJsonObject{{"id", text(event.id.text())}, {"name", text(event.name)}, {"frame", event.frame},
                                {"integer", event.integer}, {"number", event.number}, {"text", text(event.text)}});
    }
    described["events"] = events;
    sources.append(described);
  }
  result["clips"] = clips;
  result["sources"] = sources;
  // Actions per character (GAME-003): every character with Actions, or the asked ones.
  QJsonArray actions;
  for (const auto& character : animation_action_characters(document)) {
    if (!targets.empty() && std::ranges::find(targets, character.text()) == targets.end()) continue;
    const auto* character_root = document.object_of(character);
    QJsonArray entries;
    for (const auto* source : animation_character_actions(document, character)) {
      const auto placed = std::ranges::count(document.animation_clips(), source->id, &AnimationClip::source);
      entries.append(QJsonObject{{"source", text(source->id.text())}, {"name", text(source->name)},
          {"loop", source->loop}, {"fps", source->capture_fps}, {"range_start", source->range_start},
          {"range_end", source->range_end}, {"clips", static_cast<qint64>(placed)}});
    }
    actions.append(QJsonObject{{"character", text(character.text())},
        {"name", character_root ? QJsonValue(text(character_root->name)) : QJsonValue()}, {"actions", entries}});
  }
  result["actions"] = actions;
  result["truncated"] = native.truncated || layers_truncated;
  // Apply Clip's binding preview, read-only: {source, root, chosen?}.
  if (present(params, "clip_binding")) {
    if (!params.value("clip_binding").isObject()) throw Error("invalid_request", "clip_binding is {source, root, chosen}");
    const auto asked = params.value("clip_binding").toObject();
    const auto plan = animation_clip_binding_plan(document, Uuid{string(asked, "source", 128).toStdString()},
                                                  Uuid{string(asked, "root", 128).toStdString()}, clip_picks(asked));
    QJsonArray rows;
    for (const auto& row : plan.rows) {
      QJsonArray candidates;
      for (const auto& id : row.candidates) candidates.append(text(id.text()));
      rows.append(QJsonObject{{"slot", text(row.slot.text())}, {"name", text(row.name)},
          {"reference", row.reference.text().empty() ? QJsonValue() : QJsonValue(text(row.reference.text()))},
          {"target", row.target ? QJsonValue(text(row.target->text())) : QJsonValue()},
          {"status", text(animation_clip_slot_status_name(row.status))}, {"candidates", candidates},
          {"channels", static_cast<qint64>(row.channels)}});
    }
    QJsonArray unresolved;
    for (const auto& entry : plan.unresolved) unresolved.append(text(entry));
    QJsonArray root_channels;
    for (const auto& entry : plan.root_channels) root_channels.append(text(entry));
    result["clip_binding"] = QJsonObject{{"source", text(plan.source.text())}, {"root", text(plan.root.text())},
        {"reference_root", plan.reference_root.text().empty() ? QJsonValue() : QJsonValue(text(plan.reference_root.text()))},
        {"same_character", plan.same_character}, {"rows", rows}, {"unresolved", unresolved},
        {"root_channels", root_channels}, {"ready", plan.refusal.empty()}, {"refusal", text(plan.refusal)}};
  }
  return result;
}

bool timeline_method(const QString& method) {
  return method == "timeline_transport" || method == "timeline_settings" || method == "timeline_key_edit" ||
      method == "timeline_track_edit" || method == "timeline_layer_edit" || method == "timeline_clip_edit";
}

QJsonObject timeline_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  TimelineEditRequest request;
  const auto kind = string(params, "kind");
  if (method == "timeline_transport") {
    request.kind = static_cast<TimelineEditKind>(token(params, "kind", kTransportKinds));
    if (request.kind == TimelineEditKind::seek) request.frame = integer(params, "frame");
  } else if (method == "timeline_settings") {
    request.kind = static_cast<TimelineEditKind>(static_cast<std::size_t>(TimelineEditKind::range) + token(params, "kind", kSettingsKinds));
    switch (request.kind) {
      case TimelineEditKind::range:
        request.start = integer(params, "start");
        request.end = integer(params, "end");
        request.fps = optional_number(params, "fps");
        request.shutter_angle = optional_number(params, "shutter_angle");
        break;
      case TimelineEditKind::interpolation: request.interpolation = interpolation(params, "interpolation"); break;
      case TimelineEditKind::preview:
        request.enabled = flag(params, "enabled");
        if (present(params, "start") != present(params, "end")) throw Error("invalid_request", "Name both start and end");
        if ((request.has_range = present(params, "start"))) {
          request.start = integer(params, "start");
          request.end = integer(params, "end");
        }
        break;
      case TimelineEditKind::render_range_from_preview: break;
      default: request.enabled = flag(params, "enabled"); break;
    }
  } else if (method == "timeline_key_edit") {
    request.kind = static_cast<TimelineEditKind>(static_cast<std::size_t>(TimelineEditKind::key_set) + token(params, "kind", kKeyKinds));
    if (request.kind == TimelineEditKind::key_set) {
      for (const auto& item : array(params, "keys", static_cast<qsizetype>(kTimelineKeyValues))) {
        if (!item.isObject()) throw Error("invalid_request", "A key is {owner, property, frame, value, interpolation?}");
        const auto key = item.toObject();
        TimelineKeyValue value{string(key, "owner").toStdString(), string(key, "property", 256).toStdString(),
                               number(key, "frame"), key_value(key.value("value")), std::nullopt};
        if (present(key, "interpolation")) value.interpolation = interpolation(key, "interpolation");
        if (present(key, "layer")) value.layer = string(key, "layer").toStdString();
        request.values.push_back(std::move(value));
      }
    } else {
      request.keys = key_refs(params);
      if (request.kind == TimelineEditKind::key_move) {
        request.frames = integer(params, "frames");
        request.duplicate = present(params, "duplicate") && flag(params, "duplicate");
      } else if (request.kind == TimelineEditKind::key_interpolation) {
        request.interpolation = interpolation(params, "interpolation");
      } else if (request.kind == TimelineEditKind::key_tangents) {
        request.tangent_mode = static_cast<AnimationTangentMode>(token(params, "mode", kTangentModes));
        request.incoming = optional_number(params, "incoming");
        request.outgoing = optional_number(params, "outgoing");
        request.incoming_weight = optional_number(params, "incoming_weight");
        request.outgoing_weight = optional_number(params, "outgoing_weight");
      } else if (request.kind == TimelineEditKind::key_retime) {
        request.pivot = optional_number(params, "pivot").value_or(0);
        request.scale = optional_number(params, "scale").value_or(1);
        request.offset = optional_number(params, "offset").value_or(0);
        request.duplicate = present(params, "duplicate") && flag(params, "duplicate");
      }
    }
  } else if (method == "timeline_clip_edit") {
    request.kind = static_cast<TimelineEditKind>(static_cast<std::size_t>(TimelineEditKind::clip_create) + token(params, "kind", kClipKinds));
    if (present(params, "clip")) request.clip = string(params, "clip").toStdString();
    request.clips = ids(params, "clips");
    const auto policy = [&](const QString& key) -> std::optional<AnimationClipPolicy> {
      if (!present(params, key)) return std::nullopt;
      const auto parsed = parse_animation_clip_policy(string(params, key, 16).toStdString());
      if (!parsed) throw Error("invalid_request", "Before and After are inherit or none");
      return parsed;
    };
    switch (request.kind) {
      case TimelineEditKind::clip_create:
        request.clip_objects = ids(params, "objects");
        if (request.clip_objects.empty()) throw Error("invalid_request", "Name the objects whose keys go in the clip");
        break;
      case TimelineEditKind::clip_rename:
        request.clip_name = string(params, "name", 256).toStdString();
        // An Action no clip places is renamed by its source.
        if (present(params, "source")) request.clip_source = string(params, "source").toStdString();
        break;
      case TimelineEditKind::clip_timing:
        request.clip_move = optional_number(params, "move");
        request.clip_stretch = optional_number(params, "stretch");
        request.clip_start = optional_number(params, "start");
        request.clip_end = optional_number(params, "end");
        request.clip_cycle_length = optional_number(params, "cycle_length");
        if (present(params, "repeat")) request.clip_repeat = flag(params, "repeat");
        request.clip_blend_in = optional_number(params, "blend_in");
        request.clip_blend_out = optional_number(params, "blend_out");
        request.clip_before = policy("before");
        request.clip_after = policy("after");
        break;
      case TimelineEditKind::clip_split:
        request.clip_frame = optional_number(params, "frame");
        break;
      case TimelineEditKind::clip_duplicate:
        request.clip_offset = optional_number(params, "offset");
        break;
      case TimelineEditKind::clip_place:
        request.clip_source = string(params, "source").toStdString();
        if (present(params, "layer")) request.clip_layer = string(params, "layer").toStdString();
        request.clip_frame = optional_number(params, "start");
        break;
      case TimelineEditKind::clip_apply:
        request.clip_source = string(params, "source").toStdString();
        request.clip_root = string(params, "root").toStdString();
        if (present(params, "layer")) request.clip_layer = string(params, "layer").toStdString();
        request.clip_frame = optional_number(params, "start");
        request.clip_root_motion = root_motion(params);
        if (present(params, "retarget_map")) request.clip_retarget_map = string(params, "retarget_map").toStdString();
        request.clip_chosen = clip_picks(params);
        break;
      case TimelineEditKind::clip_root_motion:
        request.clip_root_motion = root_motion(params);
        break;
      // Actions (GAME-003): metadata of sources, never keyed.
      case TimelineEditKind::clip_assign:
      case TimelineEditKind::clip_set_loop:
        if (present(params, "source")) request.clip_source = string(params, "source").toStdString();
        request.clip_sources = ids(params, "sources");
        if (request.clip_source.empty() && request.clip_sources.empty())
          throw Error("invalid_request", "Name the Action's source, or several in sources");
        if (request.kind == TimelineEditKind::clip_set_loop) request.clip_loop = flag(params, "loop");
        else if (!params.contains("character"))
          throw Error("invalid_request", "Name the character, or null for none");
        else if (present(params, "character"))
          request.clip_character = string(params, "character").toStdString();
        break;
      case TimelineEditKind::clip_create_from_range: {
        request.clip_character = string(params, "character").toStdString();
        request.clip_from_keys = present(params, "from_keys") && flag(params, "from_keys");
        if (present(params, "loop")) request.clip_new_loop = flag(params, "loop");
        const auto start = optional_number(params, "start");
        const auto end = optional_number(params, "end");
        if (request.clip_from_keys && (start || end))
          throw Error("invalid_request", "Give either from_keys or the range's start and end frames, not both");
        if (!request.clip_from_keys && (!start || !end))
          throw Error("invalid_request", "Give the range's start and end frames, or from_keys");
        if (start) request.clip_range_start = *start;
        if (end) request.clip_range_end = *end;
        if (present(params, "name")) request.clip_name = string(params, "name", 256).toStdString();
        break;
      }
      // GAME-031: events of an Action, in source frames; never keyed.
      case TimelineEditKind::event_add:
      case TimelineEditKind::event_edit:
      case TimelineEditKind::event_delete: {
        request.clip_source = string(params, "source").toStdString();
        if (present(params, "event")) request.events.push_back(string(params, "event").toStdString());
        for (auto& id : ids(params, "events")) request.events.push_back(std::move(id));
        auto& event = request.event;
        if (present(params, "name")) event.name = string(params, "name", 1024).toStdString();
        event.frame = optional_number(params, "frame");
        if (present(params, "integer")) event.integer = integer(params, "integer");
        event.number = optional_number(params, "number");
        if (present(params, "text")) {
          if (!params.value("text").isString()) throw Error("invalid_request", "An event text is a string");
          event.text = params.value("text").toString().toStdString();
        }
        break;
      }
      case TimelineEditKind::event_from_markers:
        if (request.clip.empty()) throw Error("invalid_request", "Name the clip whose markers become events");
        break;
      default:
        break;
    }
    const bool needs_clip = request.kind != TimelineEditKind::clip_create && request.kind != TimelineEditKind::clip_place &&
        request.kind != TimelineEditKind::clip_apply &&
        request.kind != TimelineEditKind::clip_edit_source && request.kind < TimelineEditKind::clip_assign &&
        !(request.kind == TimelineEditKind::clip_rename && !request.clip_source.empty());
    if (needs_clip && request.clip.empty() && request.clips.empty())
      throw Error("invalid_request", "Name the clip, or several in clips");
  } else if (method == "timeline_layer_edit") {
    request.kind = static_cast<TimelineEditKind>(static_cast<std::size_t>(TimelineEditKind::layer_add) + token(params, "kind", kLayerKinds));
    if (request.kind == TimelineEditKind::layer_add) {
      request.layer_root = string(params, "root").toStdString();
      if (present(params, "name")) request.layer_name = string(params, "name", 256).toStdString();
    } else if (present(params, "layer")) {
      request.layer = string(params, "layer").toStdString();
    }
    const bool many = request.kind == TimelineEditKind::layer_delete || request.kind == TimelineEditKind::layer_weight ||
        request.kind == TimelineEditKind::layer_enabled || request.kind == TimelineEditKind::layer_blend ||
        request.kind == TimelineEditKind::layer_zero;
    if (many) request.layers = ids(params, "layers");
    if (request.kind != TimelineEditKind::layer_add && request.kind != TimelineEditKind::layer_record &&
        request.kind != TimelineEditKind::layer_solo && request.layer.empty() && request.layers.empty())
      throw Error("invalid_request", many ? "Name the layer, or several in layers" : "Name the layer");
    if (request.kind == TimelineEditKind::layer_blend) {
      const auto blend = parse_animation_layer_blend(string(params, "blend", 16).toStdString());
      if (!blend) throw Error("invalid_request", "Blend is additive or override");
      request.layer_blend = *blend;
    }
    if (request.kind == TimelineEditKind::layer_move) {
      request.layer_direction = string(params, "direction", 8) == "up" ? 1 : -1;
      if (string(params, "direction", 8) != "up" && string(params, "direction", 8) != "down")
        throw Error("invalid_request", "Direction is up or down");
    }
    if (request.kind == TimelineEditKind::layer_mask) {
      for (const auto& item : array(params, "mask", 256)) {
        if (!item.isObject()) throw Error("invalid_request", "A mask entry is {owner, children, families}");
        const auto entry = item.toObject();
        AnimationLayerMaskEntry parsed;
        parsed.owner = Uuid{string(entry, "owner").toStdString()};
        parsed.children = present(entry, "children") ? flag(entry, "children") : true;
        parsed.families = 0;
        for (const auto& family : array(entry, "families", 3)) {
          if (!family.isString()) throw Error("invalid_request", "Families are position, rotation or scale");
          const auto name = family.toString().toStdString();
          const auto bit = std::ranges::find_if(kLayerFamilies, [&](const char* entry) { return name == entry; }) -
              kLayerFamilies.begin();
          if (bit >= static_cast<std::ptrdiff_t>(kLayerFamilies.size()))
            throw Error("invalid_request", "Families are position, rotation or scale");
          parsed.families = static_cast<std::uint8_t>(parsed.families | (1u << bit));
        }
        request.layer_mask.push_back(std::move(parsed));
      }
    }
    if (request.kind == TimelineEditKind::layer_rename) request.layer_name = string(params, "name", 256).toStdString();
    if (request.kind == TimelineEditKind::layer_weight) request.layer_weight = number(params, "weight");
    if (request.kind == TimelineEditKind::layer_enabled) request.enabled = flag(params, "enabled");
  } else {
    request.kind = static_cast<TimelineEditKind>(static_cast<std::size_t>(TimelineEditKind::track_enable) + token(params, "kind", kTrackKinds));
    if (request.kind == TimelineEditKind::track_enable) {
      request.tracks = {string(params, "track").toStdString()};
      request.enabled = flag(params, "enabled");
    } else {
      request.tracks = ids(params, "tracks");
    }
    if (request.kind == TimelineEditKind::track_settings) {
      auto& edit = request.track_edit;
      edit.before = extrapolation(params, "before");
      edit.after = extrapolation(params, "after");
      edit.before_repetitions = repetitions(params, "before_repetitions");
      edit.after_repetitions = repetitions(params, "after_repetitions");
      edit.start = optional_number(params, "start");
      edit.duration = optional_number(params, "duration");
      edit.offset = optional_number(params, "offset");
    } else if (request.kind == TimelineEditKind::paste) {
      request.keys = key_refs(params);
      request.to_tracks = ids(params, "to_tracks");
      request.to_owners = ids(params, "to_owners");
    }
  }
  const auto native = editor.automation.edit_timeline(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["keys"] = refs(native.keys);
  if (request.kind == TimelineEditKind::paste) {
    QJsonArray tracks;
    for (const auto& id : native.tracks) tracks.append(text(id.text()));
    result["tracks"] = tracks;
  }
  if (request.kind <= TimelineEditKind::stop) result["frame"] = native.state.frame;
  if (native.layer) result["layer"] = text(native.layer->text());
  if (!native.clips.empty()) {
    QJsonArray clips;
    for (const auto& id : native.clips) clips.append(text(id.text()));
    result["clips"] = clips;
  }
  if (!native.sources.empty()) {
    QJsonArray sources;
    for (const auto& id : native.sources) sources.append(text(id.text()));
    result["sources"] = sources;
  }
  // GAME-031: the events add_event and events_from_markers created; the first 64 keep the receipt
  // within its retention reservation, `event_count` says how many there are.
  if (!native.events.empty()) {
    QJsonArray events;
    for (std::size_t index = 0; index < std::min<std::size_t>(native.events.size(), 64); ++index)
      events.append(text(native.events[index].text()));
    result["events"] = events;
    result["event_count"] = static_cast<qint64>(native.events.size());
  }
  result["history"] =QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
