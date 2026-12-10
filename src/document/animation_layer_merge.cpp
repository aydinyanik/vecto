// Merge Layer Down: folds an animation layer into the next layer down, or into Base, so the
// composed result stays the same, then deletes it.
#include "vecto/core/document.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

// Dense bakes write one key per frame; beyond this the merge is refused rather than stalling.
constexpr double kMergeBakeLimit = 100000.0;

struct Channel final {
  Uuid owner;
  std::string property;
};

bool same_value(double a, double b) noexcept {
  return std::abs(a - b) <= 1e-6 * std::max(1.0, std::max(std::abs(a), std::abs(b)));
}

void add_key_frames(const AnimationTrack* track, std::set<double>& frames) {
  if (!track) return;
  for (const auto& key : track->keys) frames.insert(key.frame);
}

const AnimationTrack* layer_track(const AnimationLayer& layer, const Channel& channel) {
  const auto found = std::ranges::find_if(layer.tracks, [&](const AnimationTrack& track) {
    return track.owner == channel.owner && track.property == channel.property;
  });
  return found == layer.tracks.end() ? nullptr : &*found;
}

// Every frame where something feeding this channel has a key: the channel in Base and in every
// layer, and the Weight, Enabled and Mode keys of those layers.
std::set<double> channel_key_frames(const Document& document, const Channel& channel) {
  std::set<double> frames;
  add_key_frames(document.find_base_animation_track(channel.owner, channel.property), frames);
  for (const auto& layer : document.animation_layers()) {
    const auto* track = layer_track(layer, channel);
    if (!track) continue;
    add_key_frames(track, frames);
    for (const auto property : {kAnimationLayerWeight, kAnimationLayerEnabled, kAnimationLayerBlend})
      add_key_frames(document.find_base_animation_track(layer.id, property), frames);
  }
  return frames;
}

// The frames a merged result must match at: each key, each whole frame between and around them,
// and two far frames that catch repeating or procedural motion outside the keys.
std::vector<double> check_frames(const std::set<double>& keys) {
  std::vector<double> frames(keys.begin(), keys.end());
  const double first = std::floor(*keys.begin()) - 1.0;
  const double last = std::ceil(*keys.rbegin()) + 1.0;
  for (double frame = first; frame <= last; frame += 1.0) frames.push_back(frame);
  frames.push_back(first - 1000.0);
  frames.push_back(last + 1000.0);
  std::ranges::sort(frames);
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  return frames;
}

// The value the target must hold so that, with the merged layer gone, the stack still produces
// `wanted` right after the target.
std::optional<double> target_sample(const Document& document, const AnimationLayer* target, const Channel& channel,
                                    double frame, double wanted, double reference) {
  if (!target) return wanted;
  const auto arriving = animation_layer_solve(document, *target, channel.owner, channel.property, frame);
  if (!arriving) return std::nullopt;
  const double weight = animation_layer_enabled_at(document, *target, frame)
      ? animation_layer_weight_at(document, *target, frame) : 0.0;
  if (weight <= 0.0) {
    // A silent target passes on what arrives at it, so it can only keep a layer that adds nothing here.
    if (same_value(wanted, arriving->incoming)) return reference;
    return std::nullopt;
  }
  const double change = (wanted - arriving->incoming) / weight;
  if (animation_layer_blend_at(document, *target, frame) == AnimationLayerBlend::override)
    return arriving->incoming + change;
  // An Additive Scale holds the ratio it multiplies by (D12).
  if (animation_layer_multiplies(channel.property)) {
    if (arriving->incoming == 0.0) return same_value(wanted, 0.0) ? std::optional{reference} : std::nullopt;
    return reference * (1.0 + (wanted / arriving->incoming - 1.0) / weight);
  }
  return reference + change;
}

}  // namespace

std::string Document::merge_animation_layer_down(const Uuid& id) {
  const auto* found = find_animation_layer(id);
  if (!found) return "That layer no longer exists.";
  if (std::ranges::any_of(animation_clips(), [&](const AnimationClip& clip) { return clip.layer == id; }))
    return "Merge Down needs the clips on this layer flattened to keys first.";
  // Composition is measured without Solo, which is only audition.
  Document original = *this;
  original.set_animation_layer_view({});
  const auto& merged = *original.find_animation_layer(id);
  const auto* target = animation_layer_merge_target(original, merged);
  const auto target_id = target ? std::optional{target->id} : std::nullopt;
  const std::string into = target ? "layer \"" + target->name + "\"" : std::string("Base");

  std::vector<Channel> channels;
  // A disabled track or one the mask silences adds nothing, so its keys leave with the layer.
  for (const auto& track : merged.tracks)
    if (!track.keys.empty() && track.enabled && animation_layer_masks_in(original, merged, track.owner, track.property))
      channels.push_back({track.owner, track.property});
  for (const auto& channel : channels) {
    if (target) {
      if (auto refusal = animation_layer_channel_refusal(original, *target, channel.owner, channel.property);
          !refusal.empty())
        return "Merge Down into " + into + " is not possible: " + refusal;
      if (const auto* held = layer_track(*target, channel); held && !held->enabled)
        return "Merge Down into " + into + " needs its disabled track enabled first.";
    } else if (const auto* base = original.find_base_animation_track(channel.owner, channel.property);
               base && !base->enabled) {
      return "Merge Down into Base needs its disabled track enabled first.";
    }
  }

  Document candidate = original;
  for (const auto& channel : channels) {
    const auto keys = channel_key_frames(original, channel);
    if (*keys.rbegin() - *keys.begin() > kMergeBakeLimit)
      return "Merge Down is limited to " + std::to_string(static_cast<int>(kMergeBakeLimit)) + " frames of keys.";
    const auto frames = check_frames(keys);
    // What the merged layer leaves the channel at, frame by frame.
    std::vector<double> wanted;
    wanted.reserve(frames.size());
    for (const double frame : frames) {
      const auto value = animation_layer_output(original, &merged, channel.owner, channel.property, frame);
      if (!value) return "Merge Down cannot read this channel.";
      wanted.push_back(*value);
    }
    const auto* old_target_track = target ? layer_track(*target, channel)
                                          : original.find_base_animation_track(channel.owner, channel.property);
    double reference = 0.0;
    if (target) {
      const auto held = std::ranges::find_if(target->references, [&](const AnimationLayerReference& entry) {
        return entry.owner == channel.owner && entry.property == channel.property;
      });
      if (held != target->references.end()) {
        reference = held->value;
      } else if (const auto arriving = animation_layer_solve(original, *target, channel.owner, channel.property,
                                                             *keys.begin())) {
        reference = arriving->incoming;
      }
    }
    const auto sample_at = [&](double frame, double value) {
      return target_sample(original, target, channel, frame, value, reference);
    };
    const auto key_template = [&](double frame) {
      for (const auto* track : {layer_track(merged, channel), old_target_track}) {
        if (!track) continue;
        const auto at = std::ranges::find(track->keys, frame, &AnimationKey::frame);
        if (at != track->keys.end()) return *at;
      }
      return AnimationKey{Uuid{}, frame, 0.0, AnimationInterpolation::linear};
    };

    // First try keys only where the inputs have keys, keeping their shape; a dense bake follows
    // if that does not reproduce every checked frame.
    std::vector<AnimationKey> sparse;
    std::vector<AnimationKey> dense;
    for (std::size_t index = 0; index < frames.size(); ++index) {
      const double frame = frames[index];
      const bool keyed = keys.contains(frame);
      const bool inside = frame >= *keys.begin() && frame <= *keys.rbegin();
      if (!keyed && !inside) continue;
      const auto value = sample_at(frame, wanted[index]);
      if (!value) return "Merge Down into " + into + " is not possible where it is muted or at zero weight.";
      auto key = key_template(frame);
      key.id = make_uuid_v7();
      key.value = *value;
      if (keyed) sparse.push_back(key);
      key.id = make_uuid_v7();
      key.interpolation = AnimationInterpolation::linear;
      key.tangents = {};
      key.procedure.reset();
      key.departure_procedure.reset();
      dense.push_back(std::move(key));
    }

    const auto write = [&](Document& into_document, std::vector<AnimationKey> keys_to_write) {
      if (target_id) {
        auto& layer = *std::ranges::find(into_document.mutable_animation_layers(), *target_id, &AnimationLayer::id);
        auto track = std::ranges::find_if(layer.tracks, [&](const AnimationTrack& entry) {
          return entry.owner == channel.owner && entry.property == channel.property;
        });
        if (track == layer.tracks.end()) {
          layer.tracks.push_back({make_uuid_v7(), channel.owner, channel.property, AnimationValueType::number, true, {}});
          layer.references.push_back({channel.owner, channel.property, reference});
          track = std::prev(layer.tracks.end());
        }
        track->keys = std::move(keys_to_write);
        return;
      }
      auto& tracks = into_document.mutable_animation_tracks();
      auto track = std::ranges::find_if(tracks, [&](const AnimationTrack& entry) {
        return entry.owner == channel.owner && entry.property == channel.property;
      });
      if (track == tracks.end()) {
        tracks.push_back({make_uuid_v7(), channel.owner, channel.property, AnimationValueType::number, true, {}});
        track = std::prev(tracks.end());
      }
      track->keys = std::move(keys_to_write);
    };
    const auto reproduces = [&](const Document& written) {
      Document without = written;
      std::erase_if(without.mutable_animation_layers(), [&](const AnimationLayer& layer) { return layer.id == id; });
      const auto* below = target_id ? without.find_animation_layer(*target_id) : nullptr;
      for (std::size_t index = 0; index < frames.size(); ++index) {
        const auto value = animation_layer_output(without, below, channel.owner, channel.property, frames[index]);
        if (!value || !same_value(*value, wanted[index])) return false;
      }
      return true;
    };
    Document attempt = candidate;
    write(attempt, std::move(sparse));
    if (!reproduces(attempt)) {
      attempt = candidate;
      write(attempt, std::move(dense));
      if (!reproduces(attempt))
        return "Merge Down cannot keep this motion exactly, because of repeating or procedural motion outside its "
               "keys. Nothing changed.";
    }
    candidate = std::move(attempt);
  }

  // The layer's control channels and keys go with it.
  std::erase_if(candidate.mutable_animation_layers(), [&](const AnimationLayer& layer) { return layer.id == id; });
  std::erase_if(candidate.mutable_animation_tracks(), [&](const AnimationTrack& track) { return track.owner == id; });
  if (candidate.animation_layers_->empty()) candidate.animation_layers_.reset();
  std::vector<Uuid> owners;
  for (const auto& channel : channels)
    if (std::ranges::find(owners, channel.owner) == owners.end()) owners.push_back(channel.owner);
  candidate.set_animation_layer_view(animation_layer_view_);
  *this = std::move(candidate);
  mark_object_changed(std::move(owners));
  return {};
}

}  // namespace vecto::core
