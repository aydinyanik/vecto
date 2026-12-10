#include "playback_frame_retention.hpp"

#include "animation_time_dependencies.hpp"
#include "playback_frame_dependencies.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/object_constraint.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {
namespace {
// The tracks that differ between the documents: the objects whose drawing they change
// (`affected`) and the owners the tracks themselves are stored on (`tracks`), whose samples
// tell whether a frame still holds alike. They differ for a style definition's FX tracks,
// a layer's control channels and other shared resources.
struct ChangedTracks final {
  std::vector<Uuid> affected;
  std::vector<Uuid> tracks;
};

void add_owner(std::vector<Uuid>& owners, const Uuid& owner) {
  if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
}

// Nullopt when a differing track binds no property (its missing-property warning may come or go).
std::optional<ChangedTracks> changed_track_owners(const Document& before, const Document& after) {
  std::unordered_map<Uuid, const AnimationTrack*> previous;
  for (const auto& track : before.composed_read_animation_tracks()) previous.emplace(track.id, &track);
  ChangedTracks owners;
  const auto changed = [&](const AnimationTrack& track, const Document& document) {
    if (track.enabled && !animatable_property_type(document, track.owner, track.property)) return false;
    add_owner(owners.tracks, track.owner);
    // A layer control channel changes the samples of the objects its layer moves.
    for (const auto& owner : animation_affected_owners(document, track.owner)) add_owner(owners.affected, owner);
    return true;
  };
  for (const auto& track : after.composed_read_animation_tracks()) {
    if (const auto found = previous.find(track.id); found != previous.end()) {
      const auto& old = *found->second;
      previous.erase(found);
      if (old == track) continue;
      if (!changed(old, before)) return std::nullopt;
    }
    if (!changed(track, after)) return std::nullopt;
  }
  for (const auto& [id, track] : previous) if (!changed(*track, before)) return std::nullopt;
  return owners;
}

bool same_animation_layer_settings(const Document& before, const Document& after) {
  const auto& left = before.animation_layers();
  const auto& right = after.animation_layers();
  return std::ranges::equal(left, right, [](const AnimationLayer& a, const AnimationLayer& b) {
    return a.id == b.id && a.root == b.root && a.name == b.name && a.enabled == b.enabled &&
        a.weight == b.weight && a.blend == b.blend;
  });
}

// Clip placements and source settings alike, so only source keys may differ. Those compare as
// the clips' scene-frame tracks.
bool same_animation_clip_placements(const Document& before, const Document& after) {
  if (before.animation_clips() != after.animation_clips()) return false;
  return std::ranges::equal(before.animation_sources(), after.animation_sources(),
                            [](const AnimationSource& a, const AnimationSource& b) {
    return a.id == b.id && a.name == b.name && a.capture_fps == b.capture_fps && a.range_start == b.range_start &&
        a.range_end == b.range_end && a.references == b.references;
  });
}
}  // namespace

bool playback_frame_local(const Document& document) {
  if (!playback_independent_frames(document)) return false;
  // Graphs read other times and object motion; 3D layers carry particle histories.
  if (document.has_node_graphs() || !document.node_groups().empty() || !document.layers_3d.all().empty()) return false;
  // Spring, Delay and Spring Chain carry earlier frames forward.
  for (const auto& stack : document.object_constraints.all())
    if (std::ranges::any_of(stack.tags, [](const auto& tag) { return constraint_kind_has_history(tag.kind); })) return false;
  // Denoising, deflickering and temporal stability read neighbouring frames of their input.
  // Rain Drops replays its simulation from the playback start through every earlier frame.
  for (const auto& style : document.appearance.style_definitions())
    for (const auto& effect : style.effects)
      if (effect.type == EffectType::video_denoise || effect.type == EffectType::deflicker ||
          (effect.type == EffectType::nan_cleanup && effect.nan_cleanup.method == NanCleanupMethod::frames) ||
          effect.type == EffectType::color_simplify || effect.type == EffectType::ink_lines ||
          effect.type == EffectType::rain_drops) return false;
  // Artboard Instances show their source at a mapped time (hold, offset, speed), not at the cached frame.
  if (std::ranges::any_of(document.groups(), [](const GroupIntent& group) { return group.composition.has_value(); }))
    return false;
  // Time-offset clones show their sources at other frames.
  for (const auto& modifier : document.generate_modifiers())
    if (cloner_time_offset_active(document, modifier)) return false;
  const auto keyed = [&](const Uuid& owner, std::string_view property) {
    return std::ranges::any_of(document.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
      return track.enabled && !track.keys.empty() && (owner.text().empty() || track.owner == owner) &&
          track.property == property;
    });
  };
  // A Punch cutter's travel reads its keyed transforms at neighbouring keys.
  for (const auto& boolean : document.booleans())
    if (boolean.mode == BooleanMode::punch || keyed(boolean.id, kBooleanMode)) return false;
  // Keyed composition and footage speeds integrate over the frames before.
  return !keyed({}, "composition.speed") && !keyed({}, "retime.speed");
}

bool RectangleEvaluator::retain_unchanged_playback(
    const Document& document, const std::string& evaluation,
    const std::function<std::shared_ptr<const PlaybackTimeMap>()>& make_map) {
  if (!playback_document_ || playback_document_->id() != document.id() ||
      playback_document_epoch_ != playback_restore_epoch_) return false;
  const auto& before = *playback_document_;
  // Solo is not part of document equality, but it changes every frame's composed result.
  if (before.animation_layer_view().solo != document.animation_layer_view().solo) return false;
  if (!playback_frame_local(before) || !playback_frame_local(document)) return false;
  // Everything but the tracks must be as the cached frames saw it.
  Document untracked = before;
  untracked.animation_tracks_ = document.animation_tracks_;
  untracked.animation_track_lookup_.reset(false);
  // Layer keys compare as tracks below. A changed layer setting fails this equality instead.
  if (same_animation_layer_settings(before, document)) untracked.animation_layers_ = document.animation_layers_;
  if (same_animation_clip_placements(before, document)) untracked.animation_clips_ = document.animation_clips_;
  if (!(untracked == document) || before.timeline_ != document.timeline_) return false;
  const auto owners = changed_track_owners(before, document);
  if (!owners) return false;
  // A drag republishes identical keys on every pointer move between whole frames: nothing changed.
  if (owners->tracks.empty()) return true;
  // Passive workspace boards show their own preview frames, not the cached active frame, so
  // samples at the cached frames cannot tell whether an edit of their tracks left them alike.
  if (workspace_playback_ && workspace_artboard_ && document.artboards().size() > 1)
    for (const auto& owner : owners->affected) {
      if (owner == *workspace_artboard_) continue;
      if (const auto* board = document.owning_artboard(owner); !board || board->id != *workspace_artboard_) return false;
    }
  // Unchanged tracks sample alike; values derived from samples (noise time, swatch links,
  // styles) follow their owners' samples. The changed tracks are sampled where they are
  // stored: a style's FX keys live on its definition, not on the objects it draws.
  const auto include = [&](const Uuid& owner) {
    return std::ranges::find(owners->tracks, owner) != owners->tracks.end() ||
        std::ranges::find(owners->affected, owner) != owners->affected.end();
  };
  auto& cache = PlaybackCache::instance();
  auto map = make_map();
  std::vector<PlaybackFrameSpan> kept;  // sorted as retained_spans returns them
  PlaybackFrameKey probe;
  probe.time_map = map;
  for (const auto& span : cache.retained_spans(playback_session_, evaluation)) {
    // A held entry stands for its whole span: the span must hold alike before and after.
    probe.frame = span.first;
    const auto now = probe.span();
    if (now.first == span.first && now.last == span.last &&
        sample_animation_frame(before, span.first, false, nullptr, include) ==
            sample_animation_frame(document, span.first, false, nullptr, include))
      kept.push_back(span);
  }
  const auto unchanged = [&](const PlaybackFrameKey& frame) {
    if (frame.evaluation != evaluation) return false;
    const auto span = frame.span();
    for (auto it = std::ranges::lower_bound(kept, span.first, {}, &PlaybackFrameSpan::first);
         it != kept.end() && it->first == span.first; ++it)
      if (it->last == span.last) return true;
    return false;
  };
  cache.retain_frames(playback_session_, unchanged);
  // Keys keep the source, so the hold spans the new keys use must be installed here.
  playback_time_map_ = std::move(map);
  playback_time_map_context_ = std::to_string(playback_session_->source.load()) + ":" + evaluation;
  return true;
}
}  // namespace vecto::core
