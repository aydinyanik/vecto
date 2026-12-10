// Animation clip timing, channel resolution and Create Clip capture. Composition with layers
// lives in animation_layers.cpp; Document storage and commands in animation_clip_document.cpp.
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clip_binding.hpp"

#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <variant>

namespace vecto::core {
namespace {

double clip_rate(const AnimationClip& clip) noexcept {
  return clip.cycle_length > 0.0 ? (clip.cycle_end - clip.cycle_start) / clip.cycle_length : 0.0;
}

bool same_container(const AnimationClip& clip, const std::optional<Uuid>& layer) noexcept {
  return clip.layer == layer;
}

// Clips left out while Relative root motion measures where its target stands before a clip.
thread_local std::vector<Uuid> excluded_clips;

bool excluded(const AnimationClip& clip) noexcept {
  return !excluded_clips.empty() && std::ranges::find(excluded_clips, clip.id) != excluded_clips.end();
}

// Clips on this container whose source keys this channel.
template <class Visit>
void for_each_channel_clip(const Document& document, const std::optional<Uuid>& layer, const Uuid& target,
                           std::string_view property, Visit&& visit) {
  for (const auto& clip : document.animation_clips()) {
    if (!same_container(clip, layer) || excluded(clip)) continue;
    const auto played = animation_clip_played_source(document, clip);
    const auto* source = played.get();
    if (!source) continue;
    if (property == kAnimationClipDrawingExposures) {
      // A Drawing Layer's exposures answer to one pseudo-channel.
      const auto* sheet = clip.layer ? nullptr : animation_clip_sheet(*source, clip, target);
      if (sheet && !sheet->exposures.empty()) visit(clip);
      continue;
    }
    const auto* track = animation_clip_channel_track(*source, clip, target, property);
    if (!track || !track->enabled || track->keys.empty()) continue;
    visit(clip);
  }
}

double smoothstep(double x) noexcept {
  x = std::clamp(x, 0.0, 1.0);
  return x * x * (3.0 - 2.0 * x);
}

bool earlier_start(const AnimationClip& left, const AnimationClip& right) noexcept {
  if (left.start != right.start) return left.start < right.start;
  return left.id.text() < right.id.text();
}

std::string object_name(const Document& document, const Uuid& id) {
  if (const auto* node = document.object_of(id); node && !node->name.empty()) return node->name;
  return "an object";
}

// The character whose Action the clip plays on that character's own objects; empty otherwise
// (a plain clip, or an Action retargeted onto another character).
std::optional<Uuid> action_character(const Document& document, const AnimationClip& clip) {
  const auto* source = document.find_animation_source(clip.source);
  if (!source || !source->character) return std::nullopt;
  const auto inside = [&](const AnimationClipBinding& binding) {
    for (std::optional<Uuid> cursor = binding.target; cursor; cursor = document.parent_of(*cursor))
      if (*cursor == *source->character) return true;
    return false;
  };
  if (std::ranges::none_of(clip.bindings, inside)) return std::nullopt;
  return source->character;
}

std::string channel_name(std::string_view property) {
  if (property == kTransformPositionX) return "Position X";
  if (property == kTransformPositionY) return "Position Y";
  if (property == kTransformRotation) return "Rotation";
  if (property == kTransformScaleX) return "Scale X";
  if (property == kTransformScaleY) return "Scale Y";
  if (property == kAnimationClipDrawingExposures) return "drawings";
  return std::string(property);
}

// The container the record target writes this channel to: the selected layer when it holds the
// channel, otherwise Base.
std::optional<Uuid> record_container(const Document& document, const Uuid& owner, std::string_view property) {
  if (const auto* layer = document.animation_layer_record_target(owner, property)) return layer->id;
  return std::nullopt;
}

std::string drives_message(const Document& document, const AnimationClip& clip) {
  return "Clip \"" + animation_clip_name(document, clip) +
         "\" plays this channel here. Use Edit Source on the clip to change its keys, or key it on a layer.";
}

}  // namespace

double animation_clip_source_time(const AnimationClip& clip, double frame) noexcept {
  double source = clip.cycle_start + (frame - clip.origin) * clip_rate(clip);
  const double span = clip.cycle_end - clip.cycle_start;
  if (clip.repeat && span > 0.0) {
    // Measured from the origin every time, so repeated cycles never accumulate drift.
    double offset = std::fmod(source - clip.cycle_start, span);
    if (offset < 0.0) offset += span;
    if (offset >= span) offset = 0.0;
    source = clip.cycle_start + offset;
  }
  return source;
}

double animation_clip_scene_time(const AnimationClip& clip, double source_frame) noexcept {
  const double rate = clip_rate(clip);
  if (rate <= 0.0) return clip.origin;
  return clip.origin + (source_frame - clip.cycle_start) / rate;
}

bool animation_clip_timing_valid(const AnimationClip& clip) noexcept {
  for (const double value : {clip.cycle_start, clip.cycle_end, clip.origin, clip.cycle_length, clip.start, clip.end})
    if (!std::isfinite(value)) return false;
  if (clip.end <= clip.start || clip.cycle_end < clip.cycle_start || clip.cycle_length < 0.0) return false;
  // A cycle has a length exactly when its source range does.
  if ((clip.cycle_end > clip.cycle_start) != (clip.cycle_length > 0.0)) return false;
  if (clip.repeat && (clip.cycle_end <= clip.cycle_start || clip.before != AnimationClipPolicy::none ||
                      clip.after != AnimationClipPolicy::none))
    return false;
  return true;
}

const AnimationClipBinding* animation_clip_binding_for_target(const AnimationClip& clip, const Uuid& target) noexcept {
  const auto found = std::ranges::find(clip.bindings, target, &AnimationClipBinding::target);
  return found == clip.bindings.end() ? nullptr : &*found;
}

const AnimationClipBinding* animation_clip_binding_for_slot(const AnimationClip& clip, const Uuid& slot) noexcept {
  const auto found = std::ranges::find(clip.bindings, slot, &AnimationClipBinding::slot);
  return found == clip.bindings.end() ? nullptr : &*found;
}

const AnimationTrack* animation_clip_channel_track(const AnimationSource& source, const AnimationClip& clip,
                                                   const Uuid& target, std::string_view property) {
  const auto* binding = animation_clip_binding_for_target(clip, target);
  if (!binding) return nullptr;
  // A clip on a copy or another character names the source's IDs differently.
  std::string mapped;
  std::string_view wanted = property;
  if (animation_clip_maps_ids(clip)) {
    mapped = animation_clip_slot_property(clip, property);
    wanted = mapped;
  }
  const auto found = std::ranges::find_if(source.tracks, [&](const AnimationTrack& track) {
    return track.owner == binding->slot && track.property == wanted;
  });
  return found == source.tracks.end() ? nullptr : &*found;
}

const AnimationLayerReference* animation_source_reference(const AnimationSource& source, const Uuid& slot,
                                                          std::string_view property) noexcept {
  const auto found = std::ranges::find_if(source.references, [&](const AnimationLayerReference& entry) {
    return entry.owner == slot && entry.property == property;
  });
  return found == source.references.end() ? nullptr : &*found;
}

double animation_clip_blend_in_at(const Document& document, const AnimationClip& clip, double frame) {
  double value = clip.blend_in;
  if (const auto* track = document.find_base_animation_track(clip.id, kAnimationClipBlendIn); track && track->enabled)
    if (const auto sampled = sample_track(*track, frame))
      if (const auto* number = std::get_if<double>(&*sampled)) value = *number;
  return std::clamp(value, 0.0, clip.end - clip.start);
}

double animation_clip_blend_out_at(const Document& document, const AnimationClip& clip, double frame) {
  double value = clip.blend_out;
  if (const auto* track = document.find_base_animation_track(clip.id, kAnimationClipBlendOut); track && track->enabled)
    if (const auto sampled = sample_track(*track, frame))
      if (const auto* number = std::get_if<double>(&*sampled)) value = *number;
  return std::clamp(value, 0.0, clip.end - clip.start);
}

AnimationClipMix animation_clip_mix(const Document& document, const std::optional<Uuid>& layer, const Uuid& target,
                                    std::string_view property, double frame) {
  AnimationClipMix mix;
  if (document.animation_clips().empty()) return mix;
  std::vector<const AnimationClip*> covering;
  const AnimationClip* earlier = nullptr;
  const AnimationClip* later = nullptr;
  for_each_channel_clip(document, layer, target, property, [&](const AnimationClip& clip) {
    if (animation_clip_covers(clip, frame)) {
      covering.push_back(&clip);
      return;
    }
    // Extrapolation yields to real coverage, so sequenced clips need no policy changes.
    if (clip.end <= frame && clip.after == AnimationClipPolicy::inherit) {
      if (!earlier || clip.end > earlier->end || (clip.end == earlier->end && earlier_start(*earlier, clip)))
        earlier = &clip;
    } else if (clip.start > frame && clip.before == AnimationClipPolicy::inherit) {
      if (!later || earlier_start(clip, *later)) later = &clip;
    }
  });
  mix.fallback = earlier ? earlier : later;
  if (covering.empty()) {
    // Rule 2 alone decides.
    mix.first = mix.fallback;
    mix.first_weight = mix.first ? 1.0 : 0.0;
    mix.fallback = nullptr;
    return mix;
  }
  std::ranges::sort(covering, [](const AnimationClip* a, const AnimationClip* b) { return earlier_start(*a, *b); });
  if (covering.size() >= 2) {
    // The overlap is the crossfade: the outgoing clip stays at full weight, so there is no dip.
    const auto& outgoing = *covering[0];
    const auto& incoming = *covering[1];
    const double from = incoming.start;
    const double to = std::min(outgoing.end, incoming.end);
    const double x = to > from ? smoothstep((frame - from) / (to - from)) : 1.0;
    mix.first = &outgoing;
    mix.first_weight = 1.0 - x;
    mix.second = &incoming;
    mix.second_weight = x;
    return mix;
  }
  const auto& clip = *covering.front();
  double weight = 1.0;
  bool overlapped = false;
  const auto character = action_character(document, clip);
  // A clip moving the same objects without this channel still crossfades with this one, and so
  // does another Action of the same character (D12): the channel fades to or from what lies under.
  for (const auto& other : document.animation_clips()) {
    if (&other == &clip || other.layer != layer || !animation_clip_covers(other, frame)) continue;
    const auto targets = animation_clip_targets(other);
    if (std::ranges::none_of(targets, [&](const Uuid& id) { return animation_clip_binding_for_target(clip, id); }) &&
        !(character && action_character(document, other) == character))
      continue;
    overlapped = true;
    const double from = std::max(clip.start, other.start);
    const double to = std::min(clip.end, other.end);
    const double x = to > from ? smoothstep((frame - from) / (to - from)) : 1.0;
    weight = std::min(weight, earlier_start(other, clip) ? x : 1.0 - x);
  }
  if (!overlapped) {
    // An Inherit side keeps playing the clip, so there is nothing to fade to there.
    if (clip.before != AnimationClipPolicy::inherit)
      if (const double in = animation_clip_blend_in_at(document, clip, frame); in > 0.0)
        weight = std::min(weight, smoothstep((frame - clip.start) / in));
    if (clip.after != AnimationClipPolicy::inherit)
      if (const double out = animation_clip_blend_out_at(document, clip, frame); out > 0.0)
        weight = std::min(weight, smoothstep((clip.end - frame) / out));
  }
  mix.first = &clip;
  mix.first_weight = weight;
  return mix;
}

const AnimationClip* animation_clip_resolving(const Document& document, const std::optional<Uuid>& layer,
                                              const Uuid& target, std::string_view property, double frame) {
  const auto mix = animation_clip_mix(document, layer, target, property, frame);
  return mix.first ? mix.first : mix.fallback;
}

std::optional<double> animation_clip_reference(const Document& document, const AnimationClip& clip, const Uuid& target,
                                               std::string_view property) {
  const auto played = animation_clip_played_source(document, clip);
  const auto* source = played.get();
  const auto* binding = animation_clip_binding_for_target(clip, target);
  if (!source || !binding) return std::nullopt;
  if (const auto* held = animation_source_reference(*source, binding->slot, animation_clip_slot_property(clip, property)))
    return held->value;
  // A source of absolute values measures from its first key on an Additive layer.
  const auto* track = animation_clip_channel_track(*source, clip, target, property);
  const auto* first = track && !track->keys.empty() ? std::get_if<double>(&track->keys.front().value) : nullptr;
  return first ? std::optional{*first} : std::nullopt;
}

std::optional<double> animation_clip_mixed_value(const Document& document, const std::optional<Uuid>& layer,
                                                 const Uuid& target, std::string_view property, double frame,
                                                 bool offsets, const std::function<double()>& rest) {
  const auto mix = animation_clip_mix(document, layer, target, property, frame);
  if (mix.empty()) return std::nullopt;
  const auto value_of = [&](const AnimationClip& clip) -> std::optional<double> {
    const auto value = animation_clip_channel_sample(document, clip, target, property, frame);
    if (!value || !offsets) return value;
    const auto reference = animation_clip_reference(document, clip, target, property);
    return reference ? animation_layer_additive_effect(property, *value, *reference) : std::nullopt;
  };
  double total = 0.0;
  double remaining = mix.remainder();
  for (const auto& [clip, weight] : {std::pair{mix.first, mix.first_weight}, std::pair{mix.second, mix.second_weight}}) {
    if (!clip || weight <= 0.0) continue;
    if (const auto value = value_of(*clip)) total += weight * *value;
    else remaining += weight;
  }
  if (remaining > 1e-12) {
    const auto fallback = mix.fallback ? value_of(*mix.fallback) : std::nullopt;
    total += remaining * (fallback ? *fallback : rest());
  }
  return total;
}

namespace {

std::optional<double> track_number(const AnimationTrack& track, double source_frame) {
  const auto sampled = sample_track(track, source_frame);
  const auto* value = sampled ? std::get_if<double>(&*sampled) : nullptr;
  return value ? std::optional{*value} : std::nullopt;
}

// Relative root motion (plan 10.2): the source's travel since the clip start, continued across
// Repeat cycles, added to where the target stands just before the clip.
std::optional<double> relative_root_value(const Document& document, const AnimationClip& clip, const Uuid& target,
                                          std::string_view property, const AnimationTrack& track, double frame) {
  const double span = clip.cycle_end - clip.cycle_start;
  const double rate = clip_rate(clip);
  const auto travelled = [&](double at) -> std::optional<double> {
    const auto value = track_number(track, animation_clip_source_time(clip, at));
    if (!value) return std::nullopt;
    if (!clip.repeat || span <= 0.0) return *value;
    const auto start = track_number(track, clip.cycle_start);
    const auto end = track_number(track, clip.cycle_end);
    if (!start || !end) return *value;
    const double unwrapped = (at - clip.origin) * rate;
    return *value + std::floor(unwrapped / span) * (*end - *start);
  };
  const auto now = travelled(frame);
  const auto first = travelled(clip.start);
  if (!now || !first) return std::nullopt;
  const auto stand = animation_clip_root_stand(document, clip, target, property);
  if (!stand) return std::nullopt;
  // In Place: no horizontal travel; the body still bobs.
  if (property == kTransformPositionX && animation_clip_root_motion(document, clip) == RootMotion::in_place)
    return *stand;
  return *stand + (*now - *first);
}

}  // namespace

bool animation_clip_relative_root_channel(const Document& document, const AnimationClip& clip, const Uuid& target,
                                          std::string_view property) {
  if (property != kTransformPositionX && property != kTransformPositionY) return false;
  if (!clip.root_motion && !clip.retarget_map) return false;
  return animation_clip_root_motion(document, clip) != RootMotion::absolute &&
         target == animation_clip_root_part(document, clip);
}

std::optional<double> animation_clip_root_stand(const Document& document, const AnimationClip& clip,
                                                const Uuid& target, std::string_view property) {
  // Its container just before the clip, without it. An Additive layer adds the travel to whatever
  // arrives, measured from the clip's reference.
  const AnimationLayer* layer = clip.layer ? document.find_animation_layer(*clip.layer) : nullptr;
  if (clip.layer && !layer) return std::nullopt;
  std::optional<double> stand;
  excluded_clips.push_back(clip.id);
  try {
    if (layer && animation_layer_blend_at(document, *layer, clip.start) == AnimationLayerBlend::additive)
      stand = animation_clip_reference(document, clip, target, property);
    else
      stand = animation_layer_output(document, layer, target, property, clip.start - 1e-4);
  } catch (...) {
    excluded_clips.pop_back();
    throw;
  }
  excluded_clips.pop_back();
  return stand;
}

std::optional<double> animation_clip_channel_sample(const Document& document, const AnimationClip& clip,
                                                    const Uuid& target, std::string_view property, double frame) {
  const auto played = animation_clip_played_source(document, clip);
  if (!played) return std::nullopt;
  const auto* track = animation_clip_channel_track(*played, clip, target, property);
  if (!track || !track->enabled || track->keys.empty()) return std::nullopt;
  if (animation_clip_relative_root_channel(document, clip, target, property))
    return relative_root_value(document, clip, target, property, *track, frame);
  return track_number(*track, animation_clip_source_time(clip, frame));
}

std::optional<AnimationValue> animation_clip_base_channel_value(
    const Document& document, const Uuid& target, std::string_view property, double frame,
    const std::function<std::optional<AnimationValue>()>& rest) {
  const auto mix = animation_clip_mix(document, std::nullopt, target, property, frame);
  if (mix.empty()) return std::nullopt;
  const auto rules = animation_sampling_rules(property);
  const auto sample_of = [&](const AnimationClip& clip) -> std::optional<AnimationValue> {
    const auto played = animation_clip_played_source(document, clip);
    const auto* source = played.get();
    const auto* track = source ? animation_clip_channel_track(*source, clip, target, property) : nullptr;
    if (!track || !track->enabled || track->keys.empty()) return std::nullopt;
    auto sampled = sample_track(*track, animation_clip_source_time(clip, frame), rules);
    if (!sampled) return sampled;
    return animation_clip_target_value(clip, track->value_type, std::move(*sampled));
  };
  // What each side gives and how much of the result it is, least preferred first: on equal
  // weights the later entry wins, so an overlap switches at its midpoint.
  std::vector<std::pair<AnimationValue, double>> parts;
  double remaining = mix.remainder();
  std::optional<AnimationValue> first;
  std::optional<AnimationValue> second;
  if (mix.first && mix.first_weight > 0.0) first = sample_of(*mix.first);
  if (mix.second && mix.second_weight > 0.0) second = sample_of(*mix.second);
  if (!first) remaining += mix.first_weight;
  if (!second) remaining += mix.second_weight;
  if (remaining > 1e-12) {
    auto other = mix.fallback ? sample_of(*mix.fallback) : std::nullopt;
    if (!other) other = rest();
    if (other) parts.emplace_back(std::move(*other), remaining);
  }
  if (first) parts.emplace_back(std::move(*first), mix.first_weight);
  if (second) parts.emplace_back(std::move(*second), mix.second_weight);
  if (parts.empty()) return std::nullopt;
  const auto same_kind = [&](auto probe) {
    return std::ranges::all_of(parts, [](const auto& part) { return std::holds_alternative<decltype(probe)>(part.first); });
  };
  double total = 0.0;
  for (const auto& part : parts) total += part.second;
  if (!rules.step && total > 1e-12) {
    if (same_kind(0.0)) {
      double value = 0.0;
      for (const auto& [part, weight] : parts) value += weight * std::get<double>(part);
      return AnimationValue{value / total};
    }
    if (rules.tween_integers && same_kind(std::int64_t{})) {
      double value = 0.0;
      for (const auto& [part, weight] : parts) value += weight * static_cast<double>(std::get<std::int64_t>(part));
      return AnimationValue{static_cast<std::int64_t>(std::llround(value / total))};
    }
    if (same_kind(Color{})) {
      // Pairwise, in the same space a key-to-key interpolation uses.
      Color value = std::get<Color>(parts.front().first);
      double held = parts.front().second;
      for (std::size_t index = 1; index < parts.size(); ++index) {
        held += parts[index].second;
        if (held > 1e-12)
          value = interpolate_animation_color(value, std::get<Color>(parts[index].first), parts[index].second / held);
      }
      return AnimationValue{value};
    }
  }
  // Booleans, modes, references and held values switch rather than blend.
  const auto* chosen = &parts.front();
  for (const auto& part : parts)
    if (part.second >= chosen->second) chosen = &part;
  return chosen->first;
}

bool animation_clip_drives_channel(const Document& document, const std::optional<Uuid>& layer, const Uuid& target,
                                   std::string_view property) noexcept {
  bool found = false;
  for_each_channel_clip(document, layer, target, property, [&](const AnimationClip&) { found = true; });
  return found;
}

bool animation_clip_drives_channel_always(const Document& document, const std::optional<Uuid>& layer,
                                          const Uuid& target, std::string_view property) {
  // Each clip drives its coverage, plus everything before it with Before = Inherit and everything
  // after it with After = Inherit. The channel is always driven when these cover every frame.
  constexpr double infinity = std::numeric_limits<double>::infinity();
  std::vector<std::pair<double, double>> spans;
  for_each_channel_clip(document, layer, target, property, [&](const AnimationClip& clip) {
    spans.emplace_back(clip.before == AnimationClipPolicy::inherit ? -infinity : clip.start,
                       clip.after == AnimationClipPolicy::inherit ? infinity : clip.end);
  });
  if (spans.empty()) return false;
  std::ranges::sort(spans);
  if (spans.front().first != -infinity) return false;
  double reach = spans.front().second;
  for (const auto& [first, last] : spans) {
    if (first > reach) return false;
    reach = std::max(reach, last);
  }
  return reach == infinity;
}

const AnimationClip* animation_clip_source_edit(const Document& document) noexcept {
  const auto& edited = document.animation_layer_view().source_clip;
  return edited ? document.find_animation_clip(*edited) : nullptr;
}

double animation_clip_edit_frame(const Document& document, double scene_frame) noexcept {
  const auto* clip = animation_clip_source_edit(document);
  return clip ? animation_clip_source_time(*clip, scene_frame) : scene_frame;
}

double animation_clip_scene_frame_for_edit(const Document& document, double source_frame, double near) noexcept {
  const auto* clip = animation_clip_source_edit(document);
  if (!clip) return source_frame;
  double scene = animation_clip_scene_time(*clip, source_frame);
  if (clip->repeat && clip->cycle_length > 0.0)
    scene += std::round((near - scene) / clip->cycle_length) * clip->cycle_length;
  return scene;
}

std::string animation_clip_record_refusal(const Document& document, const Uuid& owner, std::string_view property,
                                          double frame) {
  if (document.animation_clips().empty() || !animation_clip_channel_supported(property)) return {};
  if (const auto* edited = animation_clip_source_edit(document);
      edited && animation_clip_binding_for_target(*edited, owner))
    return animation_clip_source_record_refusal(document, *edited, owner, property, frame);
  const auto container = record_container(document, owner, property);
  if (const auto* clip = animation_clip_resolving(document, container, owner, property, frame))
    return drives_message(document, *clip);
  return {};
}

std::string animation_clip_channel_refusal(const Document& document, const Uuid& owner, std::string_view property) {
  if (document.animation_clips().empty() || !animation_clip_channel_supported(property)) return {};
  if (const auto* edited = animation_clip_source_edit(document);
      edited && animation_clip_binding_for_target(*edited, owner))
    return {};
  const auto container = record_container(document, owner, property);
  if (!animation_clip_drives_channel_always(document, container, owner, property)) return {};
  const AnimationClip* named = nullptr;
  for_each_channel_clip(document, container, owner, property, [&](const AnimationClip& clip) {
    if (!named) named = &clip;
  });
  return named ? drives_message(document, *named) : std::string{};
}

std::string animation_clip_source_record_refusal(const Document& document, const AnimationClip& clip,
                                                 const Uuid& owner, std::string_view property, double frame) {
  const auto name = "Clip \"" + animation_clip_name(document, clip) + "\" ";
  if (clip.retarget_map) {
    const auto* map = find_retarget_map(document, *clip.retarget_map);
    const auto source = map ? object_name(document, map->source) : std::string("the source character");
    return name + "plays " + source + "'s motion through a Retarget Map. Change it on " + source +
           ", or key this character on a layer.";
  }
  if (!animation_clip_binding_for_target(clip, owner)) return object_name(document, owner) + " is not part of " + name + ".";
  if (animation_clip_relative_root_channel(document, clip, owner, property))
    return name + "moves " + object_name(document, owner) + " by Root Motion here. Key it on a layer, or set Root "
                  "Motion to Absolute.";
  if (!animation_clip_holds_channel(clip, property))
    return clip.layer ? name + "plays on a layer, so it holds Position, Rotation and Scale only." : name + "cannot hold this.";
  if (!animation_clip_covers(clip, frame))
    return "The playhead is outside " + name + ". Move it into the clip to key its source.";
  if (clip.layer) {
    const auto* layer = document.find_animation_layer(*clip.layer);
    if (!layer) return name + "plays on a layer that no longer exists.";
    if (auto refusal = animation_layer_record_refusal(document, *layer, owner, property, frame); !refusal.empty())
      return refusal;
  }
  const auto mix = animation_clip_mix(document, clip.layer, owner, property, frame);
  const bool held = mix.first == &clip || mix.second == &clip;
  if (mix.first && !held)
    return "Clip \"" + animation_clip_name(document, *mix.first) + "\" plays this channel here instead of " + name + ".";
  const double weight = mix.first == &clip ? mix.first_weight : mix.second == &clip ? mix.second_weight : 1.0;
  if (held && weight <= 1e-9)
    return name + "has faded out here, so an edit cannot be solved for it. Key it where it plays.";
  return {};
}

std::vector<std::pair<Uuid, std::string>> animation_clip_channels(const Document& document) {
  std::vector<std::pair<Uuid, std::string>> channels;
  for (const auto& clip : document.animation_clips()) {
    const auto played = animation_clip_played_source(document, clip);
    const auto* source = played.get();
    if (!source) continue;
    for (const auto& track : source->tracks) {
      const auto* binding = animation_clip_binding_for_slot(clip, track.owner);
      if (!binding || track.keys.empty()) continue;
      auto channel = std::pair<Uuid, std::string>{binding->target, animation_clip_target_property(clip, track.property)};
      if (std::ranges::find(channels, channel) == channels.end()) channels.push_back(std::move(channel));
    }
  }
  return channels;
}

std::vector<Uuid> animation_clip_targets(const AnimationClip& clip) {
  std::vector<Uuid> targets;
  for (const auto& binding : clip.bindings)
    if (std::ranges::find(targets, binding.target) == targets.end()) targets.push_back(binding.target);
  return targets;
}

std::string animation_clip_name(const Document& document, const AnimationClip& clip) {
  if (const auto* source = document.find_animation_source(clip.source)) return source->name;
  return "Missing source";
}

const AnimationSource* animation_source_holding_track(const Document& document, const Uuid& track) noexcept {
  for (const auto& source : document.animation_sources())
    if (std::ranges::find(source.tracks, track, &AnimationTrack::id) != source.tracks.end()) return &source;
  return nullptr;
}

AnimationClipTiming animation_clip_timing(const AnimationClip& clip) noexcept {
  return {clip.cycle_start, clip.cycle_end, clip.origin, clip.cycle_length, clip.start, clip.end,
          clip.repeat, clip.before, clip.after};
}

void set_animation_clip_timing(AnimationClip& clip, const AnimationClipTiming& timing) noexcept {
  clip.cycle_start = timing.cycle_start;
  clip.cycle_end = timing.cycle_end;
  clip.origin = timing.origin;
  clip.cycle_length = timing.cycle_length;
  clip.start = timing.start;
  clip.end = timing.end;
  clip.repeat = timing.repeat;
  clip.before = timing.before;
  clip.after = timing.after;
}

AnimationClipTiming animation_clip_moved(const AnimationClipTiming& timing, double frames) noexcept {
  auto moved = timing;
  moved.origin += frames;
  moved.start += frames;
  moved.end += frames;
  return moved;
}

AnimationClipTiming animation_clip_repeated(const AnimationClipTiming& timing, bool repeat) noexcept {
  auto repeated = timing;
  repeated.repeat = repeat;
  if (repeat) {
    repeated.before = AnimationClipPolicy::none;
    repeated.after = AnimationClipPolicy::none;
  }
  return repeated;
}

AnimationClipTiming animation_clip_stretched(const AnimationClipTiming& timing, double factor) noexcept {
  auto stretched = timing;
  stretched.cycle_length = timing.cycle_length * factor;
  stretched.origin = timing.start + (timing.origin - timing.start) * factor;
  stretched.end = timing.start + (timing.end - timing.start) * factor;
  return stretched;
}

std::string animation_clip_overlap_refusal(const Document& document, const std::vector<Uuid>& changed) {
  for (const auto& id : changed) {
    const auto* clip = document.find_animation_clip(id);
    const auto played = clip ? animation_clip_played_source(document, *clip) : nullptr;
    const auto* source = played.get();
    if (!source) continue;
    // Each keyed track is a channel, and so is each Drawing Layer's exposures.
    std::vector<std::pair<Uuid, std::string>> channels;
    for (const auto& track : source->tracks)
      if (!track.keys.empty()) channels.emplace_back(track.owner, animation_clip_target_property(*clip, track.property));
    for (const auto& sheet : source->sheets)
      if (!sheet.exposures.empty()) channels.emplace_back(sheet.layer, kAnimationClipDrawingExposures);
    for (const auto& [slot, property] : channels) {
      const auto* binding = animation_clip_binding_for_slot(*clip, slot);
      if (!binding) continue;
      // Coverage edges of every clip on this container that plays the channel.
      std::vector<std::pair<double, int>> edges;
      std::vector<const AnimationClip*> playing;
      for_each_channel_clip(document, clip->layer, binding->target, property, [&](const AnimationClip& other) {
        edges.emplace_back(other.start, 1);
        edges.emplace_back(other.end, -1);
        playing.push_back(&other);
      });
      if (playing.size() < 3) continue;
      // Ends sort before starts at the same frame: touching clips do not overlap.
      std::ranges::sort(edges);
      int depth = 0;
      for (const auto& [frame, step] : edges) {
        depth += step;
        if (depth < 3) continue;
        return "Three clips would play " + object_name(document, binding->target) + " " +
               channel_name(property) + " at frame " + std::to_string(static_cast<long long>(std::floor(frame))) +
               ". Two overlapping clips crossfade; move one so no more than two overlap.";
      }
    }
  }
  return {};
}

void append_animation_clip_scene_tracks(const AnimationClipLibrary& library, std::vector<AnimationTrack>& tracks,
                                        const AnimationPlayedSources& played) {
  for (const auto& clip : library.clips) {
    const AnimationSource* source = nullptr;
    if (clip.retarget_map) {
      const auto found = std::ranges::find(played, clip.id, &AnimationPlayedSource::clip);
      source = found == played.end() ? nullptr : found->source.get();
    } else {
      const auto stored = std::ranges::find(library.sources, clip.source, &AnimationSource::id);
      source = stored == library.sources.end() ? nullptr : &*stored;
    }
    if (!source) continue;
    const double rate = clip_rate(clip);
    for (const auto& track : source->tracks) {
      const auto* binding = animation_clip_binding_for_slot(clip, track.owner);
      if (!binding || track.keys.empty()) continue;
      AnimationTrack scene = track;
      scene.id = derived_channel_id(clip.id, track.id.text());
      scene.owner = binding->target;
      scene.property = animation_clip_target_property(clip, track.property);
      for (auto& key : scene.keys) {
        key.value = animation_clip_target_value(clip, scene.value_type, std::move(key.value));
        key.frame = animation_clip_scene_time(clip, key.frame);
        // Slopes are value per frame; a faster clip changes value faster per scene frame.
        if (rate > 0.0) {
          key.tangents.incoming *= rate;
          key.tangents.outgoing *= rate;
        }
      }
      if (clip.repeat) {
        scene.settings.before = AnimationExtrapolation::repeat;
        scene.settings.after = AnimationExtrapolation::repeat;
      }
      tracks.push_back(std::move(scene));
    }
  }
}

AnimationClipCapture animation_clip_capture(const Document& document, const std::vector<Uuid>& selected,
                                            const std::optional<AnimationClipRange>& range) {
  AnimationClipCapture capture;
  if (animation_clip_source_edit(document)) {
    capture.refusal = "Finish editing the clip source first (Back in the Timeline).";
    return capture;
  }
  // An object inside another selected object is already captured with it.
  std::vector<Uuid> tops;
  for (const auto& id : selected) {
    if (!document.contains_node(id)) continue;
    bool inside = false;
    for (auto cursor = document.parent_of(id); cursor && !inside; cursor = document.parent_of(*cursor))
      inside = std::ranges::find(selected, *cursor) != selected.end();
    if (!inside && std::ranges::find(tops, id) == tops.end()) tops.push_back(id);
  }
  if (tops.empty()) {
    capture.refusal = "Select the objects to put in the clip.";
    return capture;
  }
  // The lane root is the nearest object holding every selected object.
  std::vector<Uuid> chain;
  for (std::optional<Uuid> cursor = tops.front(); cursor; cursor = document.parent_of(*cursor)) chain.push_back(*cursor);
  std::size_t depth = 0;
  for (const auto& id : tops) {
    std::size_t found = chain.size();
    for (std::optional<Uuid> cursor = id; cursor && found == chain.size(); cursor = document.parent_of(*cursor))
      if (const auto at = std::ranges::find(chain, *cursor); at != chain.end())
        found = static_cast<std::size_t>(at - chain.begin());
    if (found == chain.size()) {
      capture.refusal = "Select objects on one artboard to put them in one clip.";
      return capture;
    }
    depth = std::max(depth, found);
  }
  capture.root = tops.size() == 1 ? tops.front() : chain[depth];

  std::vector<Uuid> owners;
  const auto add_owner = [&](auto&& self, const Uuid& id) -> void {
    if (std::ranges::find(owners, id) != owners.end()) return;
    owners.push_back(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& id : tops) add_owner(add_owner, id);
  capture.objects = owners;
  const auto captured_owner = [&](const Uuid& id) { return std::ranges::find(owners, id) != owners.end(); };

  const AnimationLayer* layer = nullptr;
  if (const auto& record = document.animation_layer_view().record) {
    layer = document.find_animation_layer(*record);
    if (layer) capture.layer = layer->id;
  }
  // With a range, a clip conflicts only where it plays the channel inside the range or carries its
  // motion into the range through Inherit; clips elsewhere leave the track in charge there.
  const auto conflicts = [&](const AnimationClip& clip) {
    if (!range) return true;
    if (clip.start < range->end && clip.end > range->start) return true;
    if (clip.end <= range->start) return clip.after == AnimationClipPolicy::inherit;
    return clip.before == AnimationClipPolicy::inherit;
  };
  const auto& tracks = layer ? layer->tracks : document.base_animation_tracks();
  for (const auto& track : tracks) {
    if (!captured_owner(track.owner) || track.keys.empty()) continue;
    // A track whose keys all lie on one side of the range does not change inside it.
    if (range && (track.keys.back().frame <= range->start || track.keys.front().frame >= range->end)) continue;
    if (layer ? !animation_layer_channel_supported(track.property) : !animation_clip_channel_supported(track.property)) {
      capture.left_behind.push_back(object_name(document, track.owner) + ": " + track.property);
      continue;
    }
    if (const auto* existing = [&]() -> const AnimationClip* {
          const AnimationClip* found = nullptr;
          for_each_channel_clip(document, capture.layer, track.owner, track.property,
                                [&](const AnimationClip& clip) { if (!found && conflicts(clip)) found = &clip; });
          return found;
        }()) {
      capture.refusal = "Clip \"" + animation_clip_name(document, *existing) + "\" already plays " +
                        object_name(document, track.owner) + " " + channel_name(track.property) +
                        " here. Flatten it to keys first.";
      capture.tracks.clear();
      return capture;
    }
    capture.tracks.push_back(&track);
  }
  // Drawing Layer exposures in use go in on Base; a layer holds Position, Rotation and Scale only.
  for (const auto& id : owners) {
    const auto* group = document.find_group(id);
    if (!group || !group->drawing_sheet || group->drawing_sheet->exposures.empty()) continue;
    // Exposures are not cut at a range: they keep playing from the layer, so the output stays.
    if (layer || range) {
      capture.left_behind.push_back(object_name(document, id) + ": Drawing Layer exposures");
      continue;
    }
    const AnimationClip* existing = nullptr;
    for_each_channel_clip(document, std::nullopt, id, kAnimationClipDrawingExposures,
                          [&](const AnimationClip& clip) { if (!existing) existing = &clip; });
    if (existing) {
      capture.refusal = "Clip \"" + animation_clip_name(document, *existing) + "\" already plays the drawings of " +
                        object_name(document, id) + ". Flatten it to keys first.";
      capture.tracks.clear();
      capture.sheets.clear();
      return capture;
    }
    capture.sheets.push_back(id);
  }
  if (capture.tracks.empty() && capture.sheets.empty() && range) {
    capture.refusal = "Nothing changes between frames " + std::to_string(static_cast<long long>(std::floor(range->start))) +
                      " and " + std::to_string(static_cast<long long>(std::floor(range->end))) +
                      (layer ? " on layer \"" + layer->name + "\"." : std::string(" on Base."));
  } else if (capture.tracks.empty() && capture.sheets.empty()) {
    capture.refusal = layer ?"Nothing to put in a clip: the selection has no Position, Rotation or Scale keys on layer \"" +
                                  layer->name + "\"."
                            : std::string("Nothing to put in a clip: the selection has no keys or Drawing Layer exposures on Base.");
  }
  return capture;
}

std::optional<AnimationKeySpan> animation_character_key_span(const Document& document, const Uuid& character) {
  if (!document.contains_node(character)) return std::nullopt;
  std::vector<Uuid> owners;
  const auto add_owner = [&](auto&& self, const Uuid& id) -> void {
    owners.push_back(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  add_owner(add_owner, character);
  const auto owned = [&](const Uuid& id) { return std::ranges::find(owners, id) != owners.end(); };

  // Frames already made into Actions: where they were cut, and where their clips play now.
  std::vector<AnimationClipRange> taken;
  for (const auto& source : document.animation_sources())
    if (source.character == character) taken.push_back({source.range_start, source.range_end});
  for (const auto& clip : document.animation_clips())
    if (owned(clip.root)) taken.push_back({clip.start, clip.end});
  const auto is_taken = [&](double frame) {
    return std::ranges::any_of(taken, [&](const AnimationClipRange& range) {
      return frame >= range.start - kAnimationKeyFrameGap && frame <= range.end + kAnimationKeyFrameGap;
    });
  };

  const AnimationLayer* layer = nullptr;
  if (const auto& record = document.animation_layer_view().record) layer = document.find_animation_layer(*record);
  const auto& tracks = layer ? layer->tracks : document.base_animation_tracks();
  std::optional<AnimationKeySpan> span;
  std::vector<const AnimationTrack*> keyed;
  for (const auto& track : tracks) {
    if (!owned(track.owner)) continue;
    if (layer ? !animation_layer_channel_supported(track.property) : !animation_clip_channel_supported(track.property))
      continue;
    bool counted = false;
    for (const auto& key : track.keys) {
      if (is_taken(key.frame)) continue;
      counted = true;
      if (!span) span = AnimationKeySpan{key.frame, key.frame, true};
      span->first = std::min(span->first, key.frame);
      span->last = std::max(span->last, key.frame);
    }
    if (counted) keyed.push_back(&track);
  }
  if (!span) return std::nullopt;

  const auto same = [](const AnimationValue& a, const AnimationValue& b) {
    const auto* x = std::get_if<double>(&a);
    const auto* y = std::get_if<double>(&b);
    if (x && y) return std::abs(*x - *y) <= 1e-6 * std::max({1.0, std::abs(*x), std::abs(*y)});
    return a == b;
  };
  span->closes = span->last > span->first;
  for (const auto* track : keyed) {
    if (!span->closes) break;
    const auto rules = animation_sampling_rules(track->property);
    const auto first = sample_track(*track, span->first, rules);
    const auto last = sample_track(*track, span->last, rules);
    span->closes = first && last && same(*first, *last);
  }
  return span;
}

}  // namespace vecto::core
