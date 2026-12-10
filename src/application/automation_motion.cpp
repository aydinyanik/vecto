#include "vecto/core/automation_motion.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/motion_bake.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

// API-023: MotionCommands over explicit keys (docs/slices/API-023-motion.md). The native commands act on the
// Timeline key selection (position offsets also on the object selection): the explicit keys become that context
// for one command and the caller's selection is restored afterwards, also in the recorded undo step (API-016).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
LifecycleRefusal range(std::string message) { return {"out_of_range", std::move(message)}; }

bool contains_key(const Document& document, const TrackKeyRef& ref) {
  const auto* track = document.find_container_animation_track(ref.track);
  return track && std::ranges::find(track->keys, ref.key, &AnimationKey::id) != track->keys.end();
}
// The caller's key selection without what the edit removed.
TimelineSelection surviving(const Document& document, TimelineSelection selection) {
  std::erase_if(selection.tracks, [&](const Uuid& id) { return !document.find_container_animation_track(id); });
  std::erase_if(selection.keys, [&](const TrackKeyRef& ref) { return !contains_key(document, ref); });
  if (selection.primary_key && !contains_key(document, *selection.primary_key)) selection.primary_key.reset();
  if (selection.tracks.empty()) selection.inspect_tracks = false;
  return selection;
}
// A procedure on `base`; an empty base needs a family.
std::optional<AnimationProcedure> resolve(const MotionProcedureSpec& spec, std::optional<AnimationProcedure> base) {
  if (!base && !spec.family) return std::nullopt;
  auto p = base.value_or(AnimationProcedure{});
  if (spec.family) p.family = *spec.family;
  if (spec.direction) p.direction = *spec.direction;
  if (spec.departure) p.departure = *spec.departure;
  if (spec.arrival) p.arrival = *spec.arrival;
  if (spec.amount) p.amount = *spec.amount;
  if (spec.oscillations) p.oscillations = *spec.oscillations;
  if (spec.peak_time) p.peak_time = *spec.peak_time;
  if (spec.tail) p.tail = *spec.tail;
  if (spec.return_crossing) p.return_crossing = *spec.return_crossing;
  return p;
}
const char* side_label(MotionEditKind kind, bool handoff_only) {
  switch (kind) {
    case MotionEditKind::profiles: return handoff_only ? "Adjust Motion Handoff" : "Adjust Procedural Motion";
    case MotionEditKind::position_offset: return "Move Position Keys";
    default: return "";
  }
}
}  // namespace

MotionEditReceipt AutomationCommands::edit_motion(const AutomationState& expected, const MotionEditRequest& request) {
  auto& session = editor_.session_;
  auto& timeline = editor_.timeline_;
  MotionEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    if (receipt.refusal) { receipt.tracks.clear(); receipt.key_count = receipt.samples = 0; }
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto kind = request.kind;
  const auto& document = session.document;

  // Key references: {track, key} or {track, frame}; profile edits carry their own.
  std::vector<TimelineKeyRef> names;
  if (kind == MotionEditKind::profiles) {
    if (request.profiles.empty() || request.profiles.size() > kMotionProfileEdits)
      return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 64 profile edits"});
    for (const auto& edit : request.profiles) names.push_back(edit.key);
  } else {
    if (request.keys.empty() || request.keys.size() > kMotionKeyRefs)
      return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 256 keys"});
    names = request.keys;
  }
  std::unordered_map<std::string_view, const AnimationTrack*> tracks;  // untrusted text is never interned
  for (const auto& track : document.container_animation_tracks()) tracks.emplace(track.id.text(), &track);
  std::vector<TrackKeyRef> keys;
  std::vector<const AnimationKey*> resolved;
  std::vector<Uuid> owners;
  for (const auto& ref : names) {
    const auto found = tracks.find(ref.track);
    if (found == tracks.end()) { receipt.refused.push_back({ref.track, ref.key, "not_found"}); continue; }
    const auto& track = *found->second;
    const auto key = std::ranges::find_if(track.keys, [&](const AnimationKey& k) {
      return ref.frame ? std::abs(k.frame - *ref.frame) < kAnimationKeyFrameGap : k.id.text() == ref.key;
    });
    if (key == track.keys.end()) { receipt.refused.push_back({ref.track, ref.key, "not_found"}); continue; }
    const std::string id(key->id.text());
    const bool position = track.property == kTransformPositionX || track.property == kTransformPositionY;
    if (track.value_type != AnimationValueType::number || animation_property_requires_step(track.property) ||
        (kind == MotionEditKind::position_offset && !position)) {
      receipt.refused.push_back({ref.track, id, "not_applicable"});
      continue;
    }
    if (!track.enabled) { receipt.refused.push_back({ref.track, id, "track_disabled"}); continue; }
    if (!animation_component_editable(document, {track.owner, track.property})) {
      receipt.refused.push_back({ref.track, id, "not_editable"});
      continue;
    }
    const TrackKeyRef key_ref{track.id, key->id};
    if (std::ranges::find(keys, key_ref) != keys.end()) return finish(invalid("A key is listed twice"));
    keys.push_back(key_ref);
    resolved.push_back(&*key);
    if (std::ranges::find(owners, track.owner) == owners.end()) owners.push_back(track.owner);
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more keys cannot be edited; nothing changed"});

  // Values: procedures, handoffs, offsets and bake settings refuse before anything changes.
  std::optional<AnimationProcedure> procedure;
  if ((kind == MotionEditKind::apply || kind == MotionEditKind::curve_preset) && request.procedure) {
    procedure = resolve(*request.procedure, std::nullopt);
    if (!procedure) return finish(invalid("A procedure needs a family"));
    if (!valid_animation_procedure(*procedure)) return finish(range("The procedure's parameters are out of range"));
  }
  std::vector<MotionCommands::MotionProfileEdit> profiles;
  bool handoff_only = true;
  if (kind == MotionEditKind::profiles) {
    for (std::size_t i = 0; i < request.profiles.size(); ++i) {
      const auto& edit = request.profiles[i];
      const auto& key = *resolved[i];
      if (!edit.arrival && !edit.departure && !edit.connection) return finish(invalid("Name a profile or handoff to edit"));
      for (const bool departure : {false, true}) {
        const auto& spec = departure ? edit.departure : edit.arrival;
        if (!spec) continue;
        const auto& current = departure ? key.departure_procedure : key.procedure;
        const auto p = resolve(*spec, current.value_or(AnimationProcedure{}));
        if (!valid_animation_procedure(*p)) return finish(range("The procedure's parameters are out of range"));
        profiles.push_back({keys[i], departure, p, std::nullopt});
        handoff_only = false;
      }
      if (edit.connection) {
        auto connection = key.motion_connection;
        if (edit.connection->left) connection.left = *edit.connection->left;
        if (edit.connection->right) connection.right = *edit.connection->right;
        if (!valid_motion_connection(connection)) return finish(range("Handoffs are 0.05 to 0.95, at least 0.02 apart"));
        profiles.push_back({keys[i], false, std::nullopt, connection});
      }
    }
  }
  if (kind == MotionEditKind::position_offset && (!std::isfinite(request.offset.x) || !std::isfinite(request.offset.y)))
    return finish(range("The offset must be finite"));
  if (kind == MotionEditKind::bake && request.tolerance) {
    if (!request.feature_aware) return finish(invalid("A tolerance applies to feature-aware bakes"));
    if (!std::isfinite(*request.tolerance) || *request.tolerance < kMotionBakeMinRelativeTolerance ||
        *request.tolerance > kMotionBakeMaxRelativeTolerance)
      return finish(range("The bake tolerance is 0.0001 to 0.05"));
  }

  // The explicit keys become the command's context; the caller's selection is restored below.
  const auto caller_selection = session.selection;
  const auto caller_keys = timeline.timeline_selection;
  const auto history = session.history_revision;
  std::vector<Uuid> key_tracks;
  for (const auto& key : keys) if (std::ranges::find(key_tracks, key.track) == key_tracks.end()) key_tracks.push_back(key.track);
  timeline.timeline_selection = {key_tracks, keys, keys.back(), false, {}, {}};
  // Position keys move on the selected objects; a key transaction needs an object selection (the caller's, else
  // the keys' owners).
  if (kind == MotionEditKind::position_offset || (kind == MotionEditKind::profiles && session.selection.ordered.empty())) {
    session.selection.ordered = owners;
    session.selection.primary = owners.front();
    session.selection.range_anchor = session.selection.primary;
    session.selection.view_nodes.clear();
  }
  auto& motion = editor_.motion;
  ActionResult result{true, {}};
  const auto transaction = [&](const auto& stream) {
    result = editor_.timeline.begin_key_transaction(side_label(kind, handoff_only), keys);
    if (!result.ok) return;
    result = stream();
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  };
  switch (kind) {
    case MotionEditKind::apply: result = motion.set_selected_key_procedure(procedure, request.side); break;
    case MotionEditKind::curve_preset: result = motion.set_selected_curve_preset(procedure); break;
    case MotionEditKind::clear_dormant: result = motion.clear_selected_dormant_motion(); break;
    case MotionEditKind::profiles: transaction([&] { return motion.stream_motion_profiles(profiles); }); break;
    case MotionEditKind::position_offset: transaction([&] { return motion.stream_position_key_offset(request.offset); }); break;
    case MotionEditKind::bake: {
      auto intervals = motion_key_side_targets(document, keys, request.side);
      if (intervals.empty()) { result = {false, "The named keys have no interval on that side"}; break; }
      auto bake = motion.make_motion_bake_request(std::move(intervals), request.feature_aware);
      if (!bake.error.empty()) { result = {false, bake.error}; break; }
      if (request.tolerance) bake.relative_tolerance = *request.tolerance;
      // The bake samples authored curves only, within the native frame/key/sample budget.
      auto prepared = prepare_motion_bake(std::move(bake));
      const auto key_count = prepared.resulting_keys.size();
      const auto samples = prepared.samples;
      std::vector<MotionBakeTrack> summary;
      for (const auto& t : prepared.tracks) summary.push_back({t.track, t.first, t.last, t.intervals, t.added_keys});
      result = motion.commit_motion_bake(std::move(prepared));
      if (result.ok) { receipt.key_count = key_count; receipt.samples = samples; receipt.tracks = std::move(summary); }
      break;
    }
  }
  const bool recorded = result.ok && session.history_revision != history;
  // Restore the caller's context; the recorded step holds it on both sides.
  session.selection = caller_selection;
  timeline.timeline_selection = surviving(session.document, caller_keys);
  if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
  if (recorded && !session.undo.empty()) {
    auto& entry = session.undo.back();
    entry.before.selection = caller_selection;
    entry.before.timeline_selection = caller_keys;
    entry.after.selection = session.selection;
    entry.after.timeline_selection = timeline.timeline_selection;
  }
  receipt.committed = true;
  receipt.history_recorded = recorded;
  if (recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
