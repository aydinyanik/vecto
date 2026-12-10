// Animation clip storage and commands for the Document: Create Clip, Flatten Instance to Keys,
// removal and keys recorded into an edited source.
#include "vecto/core/animation_clip_binding.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

// Dense flattening writes one key per frame; beyond this it is refused rather than stalling.
constexpr double kFlattenBakeLimit = 100000.0;

const std::vector<AnimationSource>& no_sources() noexcept {
  static const std::vector<AnimationSource> empty;
  return empty;
}

const std::vector<AnimationClip>& no_clips() noexcept {
  static const std::vector<AnimationClip> empty;
  return empty;
}

bool same_value(double a, double b) noexcept {
  return std::abs(a - b) <= 1e-6 * std::max(1.0, std::max(std::abs(a), std::abs(b)));
}

std::string unique_source_name(const Document& document, const std::string& base) {
  const auto taken = [&](const std::string& name) {
    return std::ranges::any_of(document.animation_sources(),
                               [&](const AnimationSource& source) { return source.name == name; });
  };
  if (!taken(base)) return base;
  for (int number = 2;; ++number)
    if (auto name = base + " " + std::to_string(number); !taken(name)) return name;
}

const AnimationTrack* container_track(const Document& document, const std::optional<Uuid>& layer,
                                      const Uuid& owner, std::string_view property) {
  if (!layer) return document.find_base_animation_track(owner, property);
  const auto* held = document.find_animation_layer(*layer);
  if (!held) return nullptr;
  const auto found = std::ranges::find_if(held->tracks, [&](const AnimationTrack& track) {
    return track.owner == owner && track.property == property;
  });
  return found == held->tracks.end() ? nullptr : &*found;
}

// What a container gives a channel at a frame, in the terms its mode composes: absolute on Base
// and Override, the offset from the reference on Additive. nullopt when it gives nothing.
std::optional<double> container_effect(const Document& document, const std::optional<Uuid>& layer,
                                       const Uuid& owner, std::string_view property, double frame) {
  const AnimationLayer* held = layer ? document.find_animation_layer(*layer) : nullptr;
  if (layer && !held) return std::nullopt;
  const bool additive = held && animation_layer_blend_at(document, *held, frame) == AnimationLayerBlend::additive;
  // The container's own keys in the same terms.
  const auto own = [&]() -> std::optional<double> {
    const auto* track = container_track(document, layer, owner, property);
    if (!track || !track->enabled || track->keys.empty()) {
      if (layer) return std::nullopt;
      // Base without keys holds the authored value.
      const auto authored = animation_base_value(document, owner, property);
      const auto* number = authored ? std::get_if<double>(&*authored) : nullptr;
      return number ? std::optional{*number} : std::nullopt;
    }
    const auto sampled = sample_track(*track, frame);
    const auto* value = sampled ? std::get_if<double>(&*sampled) : nullptr;
    if (!value || !additive) return value ? std::optional{*value} : std::nullopt;
    const auto reference = std::ranges::find_if(held->references, [&](const AnimationLayerReference& entry) {
      return entry.owner == owner && entry.property == property;
    });
    if (reference == held->references.end()) return std::nullopt;
    return animation_layer_additive_effect(property, *value, reference->value);
  };
  // Where a clip fades to nothing on an Override layer, the result depends on what arrives, which keys
  // on the layer cannot express: NaN makes the comparison fail.
  if (const auto mixed = animation_clip_mixed_value(document, layer, owner, property, frame, additive, [&] {
        const auto rest = own();
        return rest ? *rest
                    : (additive ? animation_layer_additive_identity(property) : std::numeric_limits<double>::quiet_NaN());
      }))
    return mixed;
  return own();
}

bool same_animation_value(const std::optional<AnimationValue>& a, const std::optional<AnimationValue>& b) noexcept {
  if (a.has_value() != b.has_value()) return false;
  if (!a) return true;
  const auto* x = std::get_if<double>(&*a);
  const auto* y = std::get_if<double>(&*b);
  if (x && y) return same_value(*x, *y);
  const auto* c = std::get_if<Color>(&*a);
  const auto* d = std::get_if<Color>(&*b);
  if (c && d)
    return c->space == d->space && c->ink == d->ink && same_value(c->red, d->red) && same_value(c->green, d->green) &&
           same_value(c->blue, d->blue) && same_value(c->alpha, d->alpha) && same_value(c->black, d->black);
  return *a == *b;
}

// Base's own keys, otherwise the authored value; any kind of channel, no clips.
std::optional<AnimationValue> own_base_value(const Document& document, const Uuid& owner, std::string_view property,
                                             double frame) {
  if (const auto* track = document.find_base_animation_track(owner, property);
      track && track->enabled && !track->keys.empty())
    return sample_track(*track, frame, animation_sampling_rules(property));
  return animation_base_value(document, owner, property);
}

// What a container gives a channel, any kind: the layer channels as container_effect gives them,
// every other channel as Base clips over Base's own keys.
std::optional<AnimationValue> channel_effect(const Document& document, const std::optional<Uuid>& layer,
                                             const Uuid& owner, std::string_view property, double frame) {
  if (layer || animation_layer_channel_supported(property)) {
    const auto value = container_effect(document, layer, owner, property, frame);
    return value ? std::optional<AnimationValue>{*value} : std::nullopt;
  }
  if (auto mixed = animation_clip_base_channel_value(document, owner, property, frame,
                                                     [&] { return own_base_value(document, owner, property, frame); }))
    return mixed;
  return own_base_value(document, owner, property, frame);
}

// Cuts a track at `frame` without changing its curve; true when a key is already there.
bool cut_track_at(AnimationTrack& track, double frame) {
  const auto near = [frame](const AnimationKey& key) { return std::abs(key.frame - frame) < 1e-6; };
  if (std::ranges::any_of(track.keys, near)) return true;
  return split_animation_track_at(track, frame, make_uuid_v7());
}

// A Repeat clip flattened as the source's keys copied once per cycle, in scene frames.
// Each cycle keeps its keys up to its last whole frame before the next cycle starts, and
// the jump back to the cycle's start is a Step. When a cycle ends on the value the next
// one starts with, the two share one key, so a seamless loop needs no extra keys. Frames
// outside the clip get one key each side holding `outside`. nullopt when the curve cannot
// be cut exactly there (keys not spanning the cycle, formula intervals, non-number values).
std::optional<std::vector<AnimationKey>> repeat_cycle_keys(
    const AnimationClip& clip, const AnimationTrack& source, double offset,
    const std::function<std::optional<AnimationValue>(double)>& outside) {
  const double span = clip.cycle_end - clip.cycle_start;
  const double length = clip.cycle_length;
  if (!clip.repeat || span <= 0.0 || length <= 0.0 || source.keys.empty()) return std::nullopt;
  const double rate = span / length;
  const double first_whole = std::ceil(clip.start);
  const double last_whole = std::ceil(clip.end) - 1.0;
  if (first_whole > last_whole) return std::nullopt;
  const double first_cycle = std::floor((first_whole - clip.origin) / length);
  const double last_cycle = std::floor((last_whole - clip.origin) / length);
  // Beyond this many cycles a key per cycle is no lighter than the per-frame bake.
  if (last_cycle - first_cycle > kFlattenBakeLimit) return std::nullopt;

  // One cycle in source frames. Automatic slopes are fixed first, because cutting and
  // joining cycles changes the neighbors they are derived from.
  AnimationTrack cycle = source;
  for (std::size_t index = 0; index < cycle.keys.size(); ++index) {
    auto& tangents = cycle.keys[index].tangents;
    if (tangents.mode != AnimationTangentMode::automatic) continue;
    const double slope = animation_key_slope(source, index, false);
    tangents.mode = AnimationTangentMode::unified;
    tangents.incoming = slope;
    tangents.outgoing = slope;
  }
  if (!cut_track_at(cycle, clip.cycle_start) || !cut_track_at(cycle, clip.cycle_end)) return std::nullopt;
  std::erase_if(cycle.keys, [&](const AnimationKey& key) {
    return key.frame < clip.cycle_start - 1e-6 || key.frame > clip.cycle_end + 1e-6;
  });
  // Mapped into the scene cycle that starts at the clip's origin.
  for (auto& key : cycle.keys) {
    key.frame = clip.origin + (key.frame - clip.cycle_start) / rate;
    key.tangents.incoming *= rate;
    key.tangents.outgoing *= rate;
    if (offset == 0.0) continue;
    auto* number = std::get_if<double>(&key.value);
    if (!number) return std::nullopt;
    *number += offset;
  }
  const bool seamless = same_animation_value(cycle.keys.front().value, cycle.keys.back().value);

  std::vector<AnimationKey> keys;
  for (double index = first_cycle; index <= last_cycle; index += 1.0) {
    const double begin = clip.origin + index * length;
    const double next = begin + length;
    const double first = std::max(first_whole, std::ceil(begin));
    const double last = std::min(last_whole, std::ceil(next) - 1.0);
    if (first > last) continue;
    AnimationTrack piece = cycle;
    for (auto& key : piece.keys) {
      key.id = make_uuid_v7();
      key.frame += index * length;
    }
    // A covered cycle start keeps its own key; a clip starting mid-cycle is cut at its first frame.
    const double from = begin >= clip.start ? begin : first;
    const bool joins_next = seamless && std::ceil(next) <= last_whole;
    const double to = joins_next ? next : last;
    if (!cut_track_at(piece, from) || !cut_track_at(piece, to)) return std::nullopt;
    std::erase_if(piece.keys, [&](const AnimationKey& key) { return key.frame < from - 1e-6 || key.frame > to + 1e-6; });
    if (piece.keys.empty()) return std::nullopt;
    if (!keys.empty() && std::abs(keys.back().frame - piece.keys.front().frame) < 1e-6) {
      // The previous cycle ends on this cycle's start value: one key, incoming side from the
      // end of that cycle and outgoing side from the start of this one.
      auto& joined = keys.back();
      const auto& start = piece.keys.front();
      joined.interpolation = start.interpolation;
      joined.procedure = start.procedure;
      joined.departure_procedure = start.departure_procedure;
      joined.motion_connection = start.motion_connection;
      joined.tangents.mode = AnimationTangentMode::broken;
      joined.tangents.outgoing = start.tangents.outgoing;
      joined.tangents.outgoing_weight = start.tangents.outgoing_weight;
      joined.tangents.outgoing_control = start.tangents.outgoing_control;
      keys.insert(keys.end(), std::next(piece.keys.begin()), piece.keys.end());
      continue;
    }
    if (!keys.empty()) keys.back().interpolation = AnimationInterpolation::step;
    keys.insert(keys.end(), piece.keys.begin(), piece.keys.end());
  }
  if (keys.empty()) return std::nullopt;

  // None on both sides: what the container holds without the clip, held up to the clip's edges.
  if (const auto before = outside(first_whole - 1.0); before && !same_animation_value(before, keys.front().value))
    keys.insert(keys.begin(), AnimationKey{make_uuid_v7(), first_whole - 1.0, *before, AnimationInterpolation::step});
  if (const auto after = outside(last_whole + 1.0); after && !same_animation_value(after, keys.back().value)) {
    keys.back().interpolation = AnimationInterpolation::step;
    keys.push_back(AnimationKey{make_uuid_v7(), last_whole + 1.0, *after, AnimationInterpolation::step});
  }
  return keys;
}

// Writes `value` at `frame` into `track`: replaces a key on that frame, otherwise inserts one.
std::optional<Uuid> write_key(AnimationTrack& track, double frame, AnimationValue value, AnimationInterpolation interpolation,
                              const Uuid& new_id) {
  const auto at = std::ranges::find_if(track.keys, [&](const AnimationKey& key) {
    return std::abs(key.frame - frame) < kAnimationKeyFrameGap;
  });
  if (at != track.keys.end()) {
    at->value = std::move(value);
    at->interpolation = interpolation;
    return at->id;
  }
  const auto next = std::ranges::upper_bound(track.keys, frame, {}, &AnimationKey::frame);
  // Never silently truncate a procedural interval.
  if (next != track.keys.begin() && next != track.keys.end() &&
      (std::prev(next)->procedure || std::prev(next)->departure_procedure))
    return std::nullopt;
  track.keys.insert(next, AnimationKey{new_id, frame, std::move(value), interpolation});
  return new_id;
}

bool same_frame(double a, double b) noexcept { return std::abs(a - b) < kAnimationKeyFrameGap; }

// Gives the track a key at `frame` that keeps its curve: the key already there, a cubic subdivision
// of a numeric interval, or a sampled key inside a Step or constant interval. Outside the keys
// nothing is needed. False when a cut there would change the motion.
bool cut_track_for_range(AnimationTrack& track, double frame) {
  if (std::ranges::any_of(track.keys, [&](const AnimationKey& key) { return same_frame(key.frame, frame); }))
    return true;
  // A procedural tail continues past its keys; cutting it would shorten it.
  if (animation_tail_source(track, frame)) return false;
  if (track.keys.empty() || frame < track.keys.front().frame || frame > track.keys.back().frame) return true;
  if (track.value_type == AnimationValueType::number) return split_animation_track_at(track, frame, make_uuid_v7());
  const auto next = std::ranges::upper_bound(track.keys, frame, {}, &AnimationKey::frame);
  const auto interpolation = std::prev(next)->interpolation;
  if (interpolation != AnimationInterpolation::step && std::prev(next)->value != next->value) return false;
  const auto sampled = sample_track(track, frame, animation_sampling_rules(track.property));
  if (!sampled) return false;
  track.keys.insert(next, AnimationKey{make_uuid_v7(), frame, *sampled, interpolation});
  return true;
}

// Fixes an automatic tangent at the slope it has now, so the key keeps its curve when one of its
// neighbours goes to the other side of a cut.
void freeze_tangent(AnimationTrack& track, const AnimationTrack& before, std::size_t index) {
  // Only numeric curves have tangents; other tracks keep automatic ones (GAME-035: an integer
  // Draw Order track cut at a range must stay valid).
  if (track.value_type != AnimationValueType::number) return;
  auto& tangents = track.keys[index].tangents;
  if (tangents.mode != AnimationTangentMode::automatic) return;
  const double slope = animation_key_slope(before, index, false);
  tangents = {AnimationTangentMode::unified, slope, slope};
}

// One captured track cut at the range: the keys inside go to `moved` (edge keys as copies with new
// IDs), the keys at and outside stay in `residual`, which also holds the edge values where the
// range reaches past the keys. Empty when the cut would change the motion.
struct RangeCut final {
  AnimationTrack moved;
  AnimationTrack residual;
};
std::optional<RangeCut> cut_track_at_range(const AnimationTrack& track, AnimationClipRange range) {
  AnimationTrack cut = track;
  if (!cut_track_for_range(cut, range.start) || !cut_track_for_range(cut, range.end)) return std::nullopt;
  const auto inside = [&](double frame) {
    return frame >= range.start - kAnimationKeyFrameGap && frame <= range.end + kAnimationKeyFrameGap;
  };
  const auto at_edge = [&](double frame) { return same_frame(frame, range.start) || same_frame(frame, range.end); };
  // The keys whose neighbours change: each side's last key before the cut and first key after it.
  std::optional<std::size_t> before_start, after_end, first_inside, last_inside;
  for (std::size_t index = 0; index < cut.keys.size(); ++index) {
    const double frame = cut.keys[index].frame;
    if (frame <= range.start + kAnimationKeyFrameGap) before_start = index;
    if (frame >= range.end - kAnimationKeyFrameGap && !after_end) after_end = index;
    if (inside(frame)) {
      if (!first_inside) first_inside = index;
      last_inside = index;
    }
  }
  const AnimationTrack split = cut;
  for (const auto& index : {before_start, after_end, first_inside, last_inside})
    if (index) freeze_tangent(cut, split, *index);

  RangeCut result{cut, cut};
  result.moved.id = make_uuid_v7();
  result.moved.keys.clear();
  result.residual.keys.clear();
  for (const auto& key : cut.keys) {
    if (inside(key.frame)) {
      result.moved.keys.push_back(key);
      if (at_edge(key.frame)) result.moved.keys.back().id = make_uuid_v7();
    }
    if (!inside(key.frame) || at_edge(key.frame)) result.residual.keys.push_back(key);
  }
  // Where the range reaches past the keys, the residual holds the value the track had at the edge.
  for (const double edge : {range.start, range.end}) {
    if (std::ranges::any_of(result.residual.keys, [&](const AnimationKey& key) { return same_frame(key.frame, edge); }))
      continue;
    const auto sampled = sample_track(split, edge, animation_sampling_rules(split.property));
    if (!sampled) return std::nullopt;
    const auto& nearest = edge < split.keys.front().frame ? split.keys.front() : split.keys.back();
    const auto at = std::ranges::upper_bound(result.residual.keys, edge, {}, &AnimationKey::frame);
    result.residual.keys.insert(at, AnimationKey{make_uuid_v7(), edge, *sampled, nearest.interpolation});
  }
  return result;
}

}  // namespace

const std::vector<AnimationSource>& Document::animation_sources() const noexcept {
  return animation_clips_ ? animation_clips_->sources : no_sources();
}

const std::vector<AnimationClip>& Document::animation_clips() const noexcept {
  return animation_clips_ ? animation_clips_->clips : no_clips();
}

const AnimationSource* Document::find_animation_source(const Uuid& id) const noexcept {
  const auto& sources = animation_sources();
  const auto found = std::ranges::find(sources, id, &AnimationSource::id);
  return found == sources.end() ? nullptr : &*found;
}

const AnimationClip* Document::find_animation_clip(const Uuid& id) const noexcept {
  const auto& clips = animation_clips();
  const auto found = std::ranges::find(clips, id, &AnimationClip::id);
  return found == clips.end() ? nullptr : &*found;
}

AnimationClipLibrary& Document::mutable_animation_clip_library() {
  composed_animation_tracks_.reset();
  if (!animation_clips_) animation_clips_ = std::make_shared<AnimationClipLibrary>();
  else if (animation_clips_.use_count() != 1) animation_clips_ = std::make_shared<AnimationClipLibrary>(*animation_clips_);
  return *animation_clips_;
}

std::vector<Uuid> Document::animation_source_targets(const Uuid& source) const {
  std::vector<Uuid> targets;
  for (const auto& clip : animation_clips()) {
    if (clip.source != source) continue;
    for (const auto& target : animation_clip_targets(clip))
      if (std::ranges::find(targets, target) == targets.end()) targets.push_back(target);
  }
  return targets;
}

bool Document::animation_key_id_in_use(const Uuid& key) const noexcept {
  const auto holds = [&](const AnimationTrack& track) {
    return std::ranges::any_of(track.keys, [&](const AnimationKey& held) { return held.id == key; });
  };
  if (std::ranges::any_of(base_animation_tracks(), holds)) return true;
  for (const auto& layer : animation_layers())
    if (std::ranges::any_of(layer.tracks, holds)) return true;
  for (const auto& source : animation_sources())
    if (std::ranges::any_of(source.tracks, holds)) return true;
  return false;
}

std::string Document::create_animation_clip(const std::vector<Uuid>& selected, Uuid* created) {
  const auto capture = animation_clip_capture(*this, selected);
  if (!capture.refusal.empty()) return capture.refusal;
  const auto* layer = capture.layer ? find_animation_layer(*capture.layer) : nullptr;

  AnimationSource source;
  source.id = make_uuid_v7();
  const auto* root = object_of(capture.root);
  source.name = unique_source_name(*this, (root && !root->name.empty() ? root->name : std::string("Clip")) + " Clip");
  const auto* artboard = owning_artboard(capture.root);
  source.capture_fps = artboard ? timeline(artboard->id).fps : timeline().fps;
  // The new source is an Action of the object whose lane shows it.
  source.character = capture.root;
  std::vector<Uuid> moved;
  std::vector<Uuid> owners;
  double first = 0.0;
  double last = 0.0;
  bool any_key = false;
  for (const auto* track : capture.tracks) {
    source.tracks.push_back(*track);
    moved.push_back(track->id);
    if (std::ranges::find(owners, track->owner) == owners.end()) owners.push_back(track->owner);
    for (const auto& key : track->keys) {
      first = any_key ? std::min(first, key.frame) : key.frame;
      last = any_key ? std::max(last, key.frame) : key.frame;
      any_key = true;
    }
    // Layer channels carry their references, so the clip composes exactly as the keys did.
    if (layer)
      if (const auto reference = std::ranges::find_if(layer->references, [&](const AnimationLayerReference& entry) {
            return entry.owner == track->owner && entry.property == track->property;
          });
          reference != layer->references.end())
        source.references.push_back(*reference);
  }
  // The exposures in use go in, and the range covers the last exposure's end.
  for (const auto& id : capture.sheets) {
    const auto& exposures = find_group(id)->drawing_sheet->exposures;
    source.sheets.push_back({id, exposures});
    if (std::ranges::find(owners, id) == owners.end()) owners.push_back(id);
    first = any_key ? std::min(first, double(exposures.front().start)) : double(exposures.front().start);
    last = any_key ? std::max(last, double(exposures.back().end)) : double(exposures.back().end);
    any_key = true;
  }
  source.range_start = first;
  source.range_end = last;

  AnimationClip clip;
  clip.id = make_uuid_v7();
  clip.source = source.id;
  clip.layer = capture.layer;
  clip.root = capture.root;
  for (const auto& object : capture.objects) clip.bindings.push_back({object, object});
  clip.cycle_start = first;
  clip.cycle_end = last;
  clip.origin = first;
  clip.cycle_length = last - first;
  clip.start = first;
  clip.end = first + clip.cycle_length + 1.0;
  // Conversion keeps every track's extrapolation, so the motion does not change.
  clip.before = AnimationClipPolicy::inherit;
  clip.after = AnimationClipPolicy::inherit;

  // Emptying a sheet keeps every other part of the layer valid, so this cannot fail halfway.
  for (const auto& id : capture.sheets) {
    auto group = *find_group(id);
    group.drawing_sheet->exposures.clear();
    if (!replace_group(id, std::move(group))) return "The Drawing Layer's exposures could not be moved into the clip.";
  }
  const auto taken = [&](const AnimationTrack& track) { return std::ranges::find(moved, track.id) != moved.end(); };
  if (layer) {
    const auto layer_id = layer->id;
    auto& edited = *std::ranges::find(mutable_animation_layers(), layer_id, &AnimationLayer::id);
    std::erase_if(edited.tracks, taken);
    drop_unused_animation_layer_references();
  } else {
    std::erase_if(mutable_animation_tracks(), taken);
  }
  auto& library = mutable_animation_clip_library();
  library.sources.push_back(std::move(source));
  library.clips.push_back(std::move(clip));
  if (created) *created = library.clips.back().id;
  mark_object_changed(std::move(owners));
  return {};
}

bool Document::delete_animation_clip(const Uuid& id) {
  const auto* clip = find_animation_clip(id);
  if (!clip) return false;
  const auto targets = animation_clip_targets(*clip);
  std::erase_if(mutable_animation_clip_library().clips, [&](const AnimationClip& entry) { return entry.id == id; });
  // Its control channels go with it.
  std::erase_if(mutable_animation_tracks(), [&](const AnimationTrack& track) { return track.owner == id; });
  mark_object_changed(targets);
  return true;
}

bool Document::rename_animation_source(const Uuid& id, std::string name) {
  if (name.empty() || !find_animation_source(id)) return false;
  auto& source = *std::ranges::find(mutable_animation_clip_library().sources, id, &AnimationSource::id);
  if (source.name == name) return true;
  source.name = std::move(name);
  mark_changed({}, false);
  return true;
}

std::string Document::set_animation_source_character(const Uuid& id, const std::optional<Uuid>& character) {
  const auto* found = find_animation_source(id);
  if (!found) return "That Action no longer exists.";
  if (character && !object_of(*character)) return "That character's root object no longer exists.";
  if (found->character == character) return {};
  std::ranges::find(mutable_animation_clip_library().sources, id, &AnimationSource::id)->character = character;
  mark_changed({}, false);
  return {};
}

bool Document::set_animation_source_loop(const Uuid& id, bool loop) {
  const auto* found = find_animation_source(id);
  if (!found) return false;
  if (found->loop == loop) return true;
  std::ranges::find(mutable_animation_clip_library().sources, id, &AnimationSource::id)->loop = loop;
  mark_changed({}, false);
  return true;
}

std::string Document::create_animation_action_from_range(const Uuid& character, AnimationClipRange range,
                                                         std::string name, Uuid* created_source, Uuid* created_clip) {
  if (!object_of(character)) return "Select the character's root object first.";
  if (!std::isfinite(range.start) || !std::isfinite(range.end) || std::abs(range.start) > 1e9 ||
      std::abs(range.end) > 1e9 || range.end <= range.start)
    return "The range needs a start frame before its end frame.";
  const auto capture = animation_clip_capture(*this, {character}, range);
  if (!capture.refusal.empty()) return capture.refusal;
  const auto* layer = capture.layer ? find_animation_layer(*capture.layer) : nullptr;
  const auto label = [&](const AnimationTrack& track) {
    const auto* owner = object_of(track.owner);
    return (owner && !owner->name.empty() ? owner->name : std::string("An object")) + " " + track.property;
  };

  AnimationSource source;
  source.id = make_uuid_v7();
  source.name = unique_source_name(*this, name.empty() ? std::string("Action") : std::move(name));
  const auto* artboard = owning_artboard(character);
  source.capture_fps = artboard ? timeline(artboard->id).fps : timeline().fps;
  source.range_start = range.start;
  source.range_end = range.end;
  source.character = character;
  std::vector<AnimationTrack> residuals;
  std::vector<Uuid> owners;
  for (const auto* track : capture.tracks) {
    // Repeating or continuing extrapolation reads every key, so it changes when keys leave.
    if (track->settings.before != AnimationExtrapolation::hold || track->settings.after != AnimationExtrapolation::hold)
      return label(*track) + " repeats or continues past its keys. Set its extrapolation to Hold before making an "
                             "Action from a range of it.";
    auto cut = cut_track_at_range(*track, range);
    if (!cut)
      return label(*track) + " has procedural motion or a colour blend across an edge of the range. Move the range "
                             "to a key, or remove that motion first.";
    source.tracks.push_back(std::move(cut->moved));
    residuals.push_back(std::move(cut->residual));
    if (std::ranges::find(owners, track->owner) == owners.end()) owners.push_back(track->owner);
    // Layer channels carry their references, so the clip composes exactly as the keys did.
    if (layer)
      if (const auto reference = std::ranges::find_if(layer->references, [&](const AnimationLayerReference& entry) {
            return entry.owner == track->owner && entry.property == track->property;
          });
          reference != layer->references.end())
        source.references.push_back(*reference);
  }

  AnimationClip clip;
  clip.id = make_uuid_v7();
  clip.source = source.id;
  clip.layer = capture.layer;
  clip.root = capture.root;
  for (const auto& object : capture.objects) clip.bindings.push_back({object, object});
  clip.cycle_start = range.start;
  clip.cycle_end = range.end;
  clip.origin = range.start;
  clip.cycle_length = range.end - range.start;
  // The clip covers [start, end); from the end frame on, the residual key there takes over.
  clip.start = range.start;
  clip.end = range.end;
  clip.before = AnimationClipPolicy::none;
  clip.after = AnimationClipPolicy::none;

  const auto layer_id = capture.layer;
  auto& container = layer_id ? std::ranges::find(mutable_animation_layers(), *layer_id, &AnimationLayer::id)->tracks
                             : mutable_animation_tracks();
  for (auto& residual : residuals)
    *std::ranges::find(container, residual.id, &AnimationTrack::id) = std::move(residual);
  auto& library = mutable_animation_clip_library();
  library.sources.push_back(std::move(source));
  library.clips.push_back(std::move(clip));
  if (created_source) *created_source = library.sources.back().id;
  if (created_clip) *created_clip = library.clips.back().id;
  mark_object_changed(std::move(owners));
  return {};
}

std::string Document::flatten_animation_clip(const Uuid& id) {
  const auto* found = find_animation_clip(id);
  if (!found) return "That clip no longer exists.";
  // Composition is measured without Solo or source editing, which are only views.
  Document original = *this;
  original.set_animation_layer_view({});
  const auto& clip = *original.find_animation_clip(id);
  // A retargeted clip flattens what it plays: the source retargeted onto the target.
  std::string unplayable;
  const auto played = animation_clip_played_source(original, clip, &unplayable);
  const auto* source = played.get();
  if (!source) return unplayable.empty() ? std::string("The clip's source is missing.") : unplayable;
  const auto container = clip.layer;
  const AnimationLayer* layer = container ? original.find_animation_layer(*container) : nullptr;
  if (container && !layer) return "The clip's layer no longer exists.";
  const std::string into = layer ? "layer \"" + layer->name + "\"" : std::string("Base");

  struct Channel final {
    Uuid owner;
    std::string property;
    const AnimationTrack* source_track{};
  };
  std::vector<Channel> channels;
  for (const auto& track : source->tracks) {
    const auto* binding = animation_clip_binding_for_slot(clip, track.owner);
    if (!binding || !track.enabled || track.keys.empty() || !original.contains_node(binding->target)) continue;
    auto property = animation_clip_target_property(clip, track.property);
    channels.push_back({binding->target, property, &track});
    if (const auto* held = container_track(original, container, binding->target, property); held && !held->enabled)
      return "Flatten into " + into + " needs its disabled track enabled first.";
  }

  // The clip alone on its container: what a per-frame bake writes, so other clips keep playing over it.
  Document isolated = original;
  std::erase_if(isolated.mutable_animation_clip_library().clips, [&](const AnimationClip& entry) {
    return entry.id != id && entry.layer == container;
  });
  Document without = original;
  std::erase_if(without.mutable_animation_clip_library().clips,
                [&](const AnimationClip& entry) { return entry.id == id; });
  Document candidate = without;
  for (const auto& channel : channels) {
    // Frames the result must match at: mapped keys, clip edges, the container's own keys, every
    // whole frame between them, and two far frames for repeating or procedural motion.
    std::set<double> keys;
    for (const auto& key : channel.source_track->keys) keys.insert(animation_clip_scene_time(clip, key.frame));
    keys.insert(clip.start);
    keys.insert(clip.end - 1.0);
    if (const auto* held = container_track(original, container, channel.owner, channel.property))
      for (const auto& key : held->keys) keys.insert(key.frame);
    const double first = std::floor(*keys.begin());
    const double last = std::ceil(*keys.rbegin());
    if (last - first > kFlattenBakeLimit)
      return "Flatten is limited to " + std::to_string(static_cast<int>(kFlattenBakeLimit)) + " frames.";
    std::vector<double> frames(keys.begin(), keys.end());
    for (double frame = first - 1.0; frame <= last + 1.0; frame += 1.0) frames.push_back(frame);
    frames.push_back(first - 1000.0);
    frames.push_back(last + 1000.0);
    std::ranges::sort(frames);
    frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
    std::vector<std::optional<AnimationValue>> wanted;
    wanted.reserve(frames.size());
    for (const double frame : frames)
      wanted.push_back(channel_effect(original, container, channel.owner, channel.property, frame));

    // Additive layers store values from their reference; the clip's offsets keep their meaning.
    double reference = 0.0;
    std::optional<double> introduced_reference;
    if (layer) {
      const auto held = std::ranges::find_if(layer->references, [&](const AnimationLayerReference& entry) {
        return entry.owner == channel.owner && entry.property == channel.property;
      });
      const auto* binding = animation_clip_binding_for_target(clip, channel.owner);
      const auto* from_source = animation_source_reference(*source, binding->slot, channel.source_track->property);
      if (held != layer->references.end()) reference = held->value;
      else {
        const auto* first_value = std::get_if<double>(&channel.source_track->keys.front().value);
        reference = from_source ? from_source->value : (first_value ? *first_value : 0.0);
        introduced_reference = reference;
      }
    }
    const auto type = channel.source_track->value_type;
    const auto write = [&](Document& written, std::vector<AnimationKey> written_keys) {
      if (layer) {
        auto& edited = *std::ranges::find(written.mutable_animation_layers(), layer->id, &AnimationLayer::id);
        if (introduced_reference) edited.references.push_back({channel.owner, channel.property, *introduced_reference});
        auto track = std::ranges::find_if(edited.tracks, [&](const AnimationTrack& entry) {
          return entry.owner == channel.owner && entry.property == channel.property;
        });
        if (track == edited.tracks.end()) {
          edited.tracks.push_back({make_uuid_v7(), channel.owner, channel.property, AnimationValueType::number, true, {}});
          track = std::prev(edited.tracks.end());
        }
        track->keys = std::move(written_keys);
        return;
      }
      auto& tracks = written.mutable_animation_tracks();
      auto track = std::ranges::find_if(tracks, [&](const AnimationTrack& entry) {
        return entry.owner == channel.owner && entry.property == channel.property;
      });
      if (track == tracks.end()) {
        tracks.push_back({make_uuid_v7(), channel.owner, channel.property, type, true, {}});
        track = std::prev(tracks.end());
        track->color_hue_route = channel.source_track->color_hue_route;
      }
      track->keys = std::move(written_keys);
    };
    // A per-frame bake is checked on whole frames only; kept keys on every listed frame.
    const auto reproduces = [&](const Document& written, bool whole_frames) {
      for (std::size_t index = 0; index < frames.size(); ++index) {
        if (whole_frames && std::floor(frames[index]) != frames[index]) continue;
        const auto value = channel_effect(written, container, channel.owner, channel.property, frames[index]);
        if (!same_animation_value(value, wanted[index])) return false;
      }
      return true;
    };
    // Additive values compose as offsets (ratios for Scale, D12); written keys hold the reference
    // with that effect.
    const bool additive_now = layer && animation_layer_may_be_additive(original, *layer);
    const auto stored = [&](double effect) {
      return additive_now ? animation_layer_additive_sample(channel.property, effect, reference) : effect;
    };

    // First the source keys themselves, mapped into scene frames, when nothing else feeds the channel.
    std::optional<Document> attempt;
    const auto* own = container_track(original, container, channel.owner, channel.property);
    const bool only_clip = !own || own->keys.empty();
    double offset = 0.0;
    if (additive_now) {
      const auto* binding = animation_clip_binding_for_target(clip, channel.owner);
      const auto* from_source = animation_source_reference(*source, binding->slot, channel.source_track->property);
      offset = reference - (from_source ? from_source->value : reference);
    }
    // Shifted source keys cannot carry an Additive Scale measured from another reference: the bake does.
    const bool keys_fit = !(additive_now && animation_layer_multiplies(channel.property) && offset != 0.0);
    if (!clip.repeat && only_clip && keys_fit) {
      const double rate = clip.cycle_length > 0.0 ? (clip.cycle_end - clip.cycle_start) / clip.cycle_length : 0.0;
      std::vector<AnimationKey> mapped = channel.source_track->keys;
      bool valid = true;
      for (auto& key : mapped) {
        key.id = make_uuid_v7();
        key.frame = animation_clip_scene_time(clip, key.frame);
        key.value = animation_clip_target_value(clip, type, std::move(key.value));
        if (rate > 0.0) {
          key.tangents.incoming *= rate;
          key.tangents.outgoing *= rate;
        }
        if (!additive_now) continue;
        if (auto* number = std::get_if<double>(&key.value)) *number += offset;
        else valid = false;
      }
      if (valid && (rate > 0.0 || mapped.size() == 1)) {
        attempt = candidate;
        write(*attempt, std::move(mapped));
        auto& tracks = layer ? std::ranges::find(attempt->mutable_animation_layers(), layer->id, &AnimationLayer::id)->tracks
                             : attempt->mutable_animation_tracks();
        const auto written = std::ranges::find_if(tracks, [&](const AnimationTrack& entry) {
          return entry.owner == channel.owner && entry.property == channel.property;
        });
        written->settings = channel.source_track->settings;
        if (!reproduces(*attempt, false)) attempt.reset();
      }
    }
    if (clip.repeat && only_clip && keys_fit) {
      // A Repeat clip: the source's keys once per cycle, checked on whole frames like the bake.
      const auto outside = [&](double frame) {
        auto value = channel_effect(isolated, container, channel.owner, channel.property, frame);
        if (value)
          if (const auto* number = std::get_if<double>(&*value)) *value = stored(*number);
        return value;
      };
      if (auto cycles = repeat_cycle_keys(clip, *channel.source_track, offset, outside)) {
        for (auto& key : *cycles) key.value = animation_clip_target_value(clip, type, std::move(key.value));
        attempt = candidate;
        write(*attempt, std::move(*cycles));
        if (!reproduces(*attempt, true)) attempt.reset();
      }
    }
    if (!attempt) {
      // Otherwise one linear key on every whole frame of the range and one beyond each end, so a None
      // side returns to what the container holds without the clip.
      // Booleans, modes and held values keep Step keys.
      const auto interpolation = continuous_animation_type(type) && !animation_sampling_rules(channel.property).step
                                     ? AnimationInterpolation::linear
                                     : AnimationInterpolation::step;
      // Relative root motion starts where the target stands before the clip, which the clips left
      // out of `isolated` move: their share comes back by the clip's weight.
      double stand_shift = 0.0;
      const auto* alone = isolated.find_animation_clip(id);
      if (alone && animation_clip_relative_root_channel(original, clip, channel.owner, channel.property)) {
        const auto before = animation_clip_root_stand(original, clip, channel.owner, channel.property);
        const auto isolated_stand = animation_clip_root_stand(isolated, *alone, channel.owner, channel.property);
        if (before && isolated_stand) stand_shift = *before - *isolated_stand;
      }
      const auto clip_weight = [&](double frame) {
        const auto mix = animation_clip_mix(isolated, container, channel.owner, channel.property, frame);
        if (mix.first && mix.first->id == id) return mix.first_weight;
        if (mix.second && mix.second->id == id) return mix.second_weight;
        return mix.fallback && mix.fallback->id == id ? mix.remainder() : 0.0;
      };
      std::vector<AnimationKey> dense;
      for (double frame = first - 1.0; frame <= last + 1.0; frame += 1.0) {
        auto value = channel_effect(isolated, container, channel.owner, channel.property, frame);
        if (!value || !finite_animation_value(*value)) continue;
        if (auto* number = std::get_if<double>(&*value); number && stand_shift != 0.0)
          *number += clip_weight(frame) * stand_shift;
        if (const auto* number = std::get_if<double>(&*value)) *value = stored(*number);
        dense.push_back({make_uuid_v7(), frame, std::move(*value), interpolation});
      }
      if (dense.empty()) continue;
      attempt = candidate;
      write(*attempt, std::move(dense));
      if (!reproduces(*attempt, true))
        return "Flatten cannot keep this motion exactly: repeating or procedural motion outside the clip's keys, "
               "a fade into what arrives on an Override layer, or another clip blending with this one. Nothing changed.";
    }
    candidate = std::move(*attempt);
  }
  std::vector<Uuid> owners;
  for (const auto& channel : channels)
    if (std::ranges::find(owners, channel.owner) == owners.end()) owners.push_back(channel.owner);
  // Drawing Layer exposures come back into the exposures in use, as the clip showed them.
  if (auto refusal = flatten_animation_clip_sheets(original, clip, candidate, owners); !refusal.empty()) return refusal;
  std::erase_if(candidate.mutable_animation_tracks(), [&](const AnimationTrack& track) { return track.owner == id; });
  candidate.set_animation_layer_view(animation_layer_view_);
  *this = std::move(candidate);
  mark_object_changed(std::move(owners));
  return {};
}

std::optional<TrackKeyRef> Document::upsert_source_key(const AnimationClip& clip, const Uuid& owner, std::string property,
                                                       double frame, AnimationValue value,
                                                       AnimationInterpolation interpolation,
                                                       std::optional<Uuid> requested_key) {
  if (!std::isfinite(frame) || !finite_animation_value(value) || (requested_key && !is_uuid_v7(requested_key->text())))
    return std::nullopt;
  if (!animation_clip_source_record_refusal(*this, clip, owner, property, frame).empty()) return std::nullopt;
  const auto type = animatable_property_type(*this, owner, property);
  if (!type || !animation_value_matches(*type, value)) return std::nullopt;
  const auto* source = find_animation_source(clip.source);
  const auto* binding = animation_clip_binding_for_target(clip, owner);
  if (!source || !binding) return std::nullopt;
  if (!animation_layer_channel_supported(property)) {
    // Outside the layer channels only Base clips hold it, and it plays as keyed where the clip has
    // full weight, so the edited value is the key.
    if (requested_key && animation_key_id_in_use(*requested_key)) return std::nullopt;
    const auto source_id = source->id;
    const auto slot = binding->slot;
    // The source keeps its own IDs; a clip on a copy or another character maps them.
    const auto slot_property = animation_clip_slot_property(clip, property);
    value = animation_clip_slot_value(clip, *type, std::move(value));
    auto& edited = *std::ranges::find(mutable_animation_clip_library().sources, source_id, &AnimationSource::id);
    auto found = std::ranges::find_if(edited.tracks, [&](const AnimationTrack& entry) {
      return entry.owner == slot && entry.property == slot_property;
    });
    if (found == edited.tracks.end()) {
      edited.tracks.push_back({make_uuid_v7(), slot, slot_property, *type, true, {}});
      found = std::prev(edited.tracks.end());
    }
    if (found->value_type != *type) return std::nullopt;
    const auto written = write_key(*found, animation_clip_source_time(clip, frame), std::move(value), interpolation,
                                   requested_key.value_or(make_uuid_v7()));
    if (!written) return std::nullopt;
    const auto track_id = found->id;
    mark_object_changed(animation_source_targets(source_id));
    return TrackKeyRef{track_id, *written};
  }
  const auto* number = std::get_if<double>(&value);
  if (!number) return std::nullopt;
  const auto* layer = clip.layer ? find_animation_layer(*clip.layer) : nullptr;
  const auto solve = layer ? animation_layer_solve(*this, *layer, owner, property, frame)
                           : animation_base_solve(*this, owner, property, frame);
  if (!solve) return std::nullopt;
  // A fading clip moves the result by its weight per unit of its sample.
  const auto mix = animation_clip_mix(*this, clip.layer, owner, property, frame);
  const double clip_weight = mix.first == &clip ? mix.first_weight : mix.second == &clip ? mix.second_weight : 1.0;
  const bool additive = layer && animation_layer_blend_at(*this, *layer, frame) == AnimationLayerBlend::additive;
  // An Additive Scale moves by its ratio, measured from the clip's reference (a new channel's is
  // what arrives), so per unit of sample by the slope over that reference (D12).
  const double measured_from = animation_clip_reference(*this, clip, owner, property).value_or(solve->incoming);
  const double slope = clip_weight * (additive ? animation_layer_additive_sample_slope(property, solve->slope, measured_from)
                                               : solve->slope);
  if (std::abs(slope) <= 1e-9) return std::nullopt;
  const auto* track = animation_clip_channel_track(*source, clip, owner, property);
  const auto slot_property = animation_clip_slot_property(clip, property);
  const auto* held_reference = animation_source_reference(*source, binding->slot, slot_property);
  // The final result moves by `slope` per unit of the source sample.
  double current = solve->incoming;
  const double source_frame = animation_clip_source_time(clip, frame);
  if (track && track->enabled && !track->keys.empty()) {
    const auto sampled = sample_track(*track, source_frame);
    if (const auto* held = sampled ? std::get_if<double>(&*sampled) : nullptr) current = *held;
  } else if (additive && held_reference) {
    current = held_reference->value;
  }
  const double stored = current + (*number - solve->final_value) / slope;
  if (!std::isfinite(stored)) return std::nullopt;
  const Uuid key_id = requested_key.value_or(make_uuid_v7());
  if (requested_key && animation_key_id_in_use(key_id)) return std::nullopt;

  const auto source_id = source->id;
  const auto slot = binding->slot;
  auto& edited = *std::ranges::find(mutable_animation_clip_library().sources, source_id, &AnimationSource::id);
  auto found = std::ranges::find_if(edited.tracks, [&](const AnimationTrack& entry) {
    return entry.owner == slot && entry.property == slot_property;
  });
  if (found == edited.tracks.end()) {
    // A channel new to the source measures from the value arriving at its layer.
    if (layer && !held_reference)
      edited.references.push_back({slot, slot_property, additive ? solve->incoming : stored});
    edited.tracks.push_back({make_uuid_v7(), slot, slot_property, AnimationValueType::number, true, {}});
    found = std::prev(edited.tracks.end());
  }
  const auto written = write_key(*found, source_frame, stored, interpolation, key_id);
  if (!written) return std::nullopt;
  const auto track_id = found->id;
  mark_object_changed(animation_source_targets(source_id));
  return TrackKeyRef{track_id, *written};
}

// After object removal: a clip without its lane root or layer goes. Bindings to removed objects
// stay, diagnosed, so nothing rebinds silently.
void Document::prune_animation_clips() noexcept {
  if (!animation_clips_) return;
  // A map whose character is gone leaves its clips showing a missing map.
  const auto gone = [&](const RetargetMap& map) { return !contains_node(map.source) || !contains_node(map.target); };
  if (std::ranges::any_of(animation_clips_->maps, gone)) std::erase_if(mutable_animation_clip_library().maps, gone);
  // An Action whose character is gone stays as a source of no character.
  const auto orphaned = [&](const AnimationSource& source) { return source.character && !contains_node(*source.character); };
  if (std::ranges::any_of(animation_clips_->sources, orphaned))
    for (auto& source : mutable_animation_clip_library().sources)
      if (orphaned(source)) source.character.reset();
  const auto stale = [&](const AnimationClip& clip) {
    return !contains_node(clip.root) || (clip.layer && !find_animation_layer(*clip.layer));
  };
  if (std::ranges::none_of(animation_clips_->clips, stale)) return;
  std::vector<Uuid> removed;
  for (const auto& clip : animation_clips_->clips)
    if (stale(clip)) removed.push_back(clip.id);
  std::erase_if(mutable_animation_clip_library().clips, stale);
  std::erase_if(mutable_animation_tracks(), [&](const AnimationTrack& track) {
    return std::ranges::find(removed, track.owner) != removed.end();
  });
}

std::vector<const AnimationSource*> animation_character_actions(const Document& document, const Uuid& character) {
  std::vector<const AnimationSource*> actions;
  for (const auto& source : document.animation_sources())
    if (source.character == character) actions.push_back(&source);
  return actions;
}

std::vector<Uuid> animation_action_characters(const Document& document) {
  std::vector<Uuid> characters;
  for (const auto& source : document.animation_sources())
    if (source.character && std::ranges::find(characters, *source.character) == characters.end())
      characters.push_back(*source.character);
  return characters;
}

std::optional<Uuid> animation_source_default_character(const AnimationClipLibrary& library, const Uuid& source) {
  const auto found = std::ranges::find(library.clips, source, &AnimationClip::source);
  return found == library.clips.end() ? std::nullopt : std::optional{found->root};
}

}  // namespace vecto::core
