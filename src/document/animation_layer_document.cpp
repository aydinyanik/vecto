// Animation layer storage and container routing for the Document.
#include "vecto/core/document.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
const std::vector<AnimationLayer>& no_animation_layers() noexcept {
  static const std::vector<AnimationLayer> empty;
  return empty;
}
}  // namespace

const std::vector<AnimationLayer>& Document::animation_layers() const noexcept {
  return animation_layers_ ? *animation_layers_ : no_animation_layers();
}

const AnimationLayer* Document::find_animation_layer(const Uuid& id) const noexcept {
  const auto& layers = animation_layers();
  const auto found = std::ranges::find(layers, id, &AnimationLayer::id);
  return found == layers.end() ? nullptr : &*found;
}

const AnimationLayer* Document::animation_layer_holding_track(const Uuid& track) const noexcept {
  for (const auto& layer : animation_layers())
    if (std::ranges::find(layer.tracks, track, &AnimationTrack::id) != layer.tracks.end()) return &layer;
  return nullptr;
}

std::vector<AnimationLayer>& Document::mutable_animation_layers() {
  composed_animation_tracks_.reset();
  if (!animation_layers_) animation_layers_ = std::make_shared<std::vector<AnimationLayer>>();
  else if (animation_layers_.use_count() != 1)
    animation_layers_ = std::make_shared<std::vector<AnimationLayer>>(*animation_layers_);
  return *animation_layers_;
}

std::vector<AnimationTrack>& Document::mutable_animation_tracks_holding(const Uuid& track) {
  if (const auto* source = animation_source_holding_track(*this, track)) {
    const auto id = source->id;
    auto& sources = mutable_animation_clip_library().sources;
    return std::ranges::find(sources, id, &AnimationSource::id)->tracks;
  }
  const auto* holder = animation_layer_holding_track(track);
  if (!holder) return mutable_animation_tracks();
  const auto id = holder->id;
  auto& layers = mutable_animation_layers();
  return std::ranges::find(layers, id, &AnimationLayer::id)->tracks;
}

const AnimationTrack* Document::find_container_animation_track(const Uuid& id) const noexcept {
  if (const auto* track = find_base_animation_track(id)) return track;
  for (const auto& layer : animation_layers()) {
    const auto found = std::ranges::find(layer.tracks, id, &AnimationTrack::id);
    if (found != layer.tracks.end()) return &*found;
  }
  for (const auto& source : animation_sources()) {
    const auto found = std::ranges::find(source.tracks, id, &AnimationTrack::id);
    if (found != source.tracks.end()) return &*found;
  }
  return nullptr;
}

const AnimationTrack* Document::find_container_animation_track(
    const Uuid& owner, std::string_view property) const noexcept {
  if (const auto* layer = animation_layer_record_target(owner, property)) {
    const auto found = std::ranges::find_if(layer->tracks, [&](const AnimationTrack& track) {
      return track.owner == owner && track.property == property;
    });
    return found == layer->tracks.end() ? nullptr : &*found;
  }
  return find_base_animation_track(owner, property);
}

const AnimationTrack* Document::find_composed_read_animation_track(
    const Uuid& owner, std::string_view property) const noexcept {
  if (const auto* track = find_base_animation_track(owner, property)) return track;
  for (const auto& layer : animation_layers()) {
    const auto found = std::ranges::find_if(layer.tracks, [&](const AnimationTrack& track) {
      return track.owner == owner && track.property == property;
    });
    if (found != layer.tracks.end()) return &*found;
  }
  return nullptr;
}

const std::vector<AnimationTrack>& Document::composed_read_animation_tracks() const noexcept {
  const bool layer_tracks = animation_layers_ && std::ranges::any_of(*animation_layers_, [](const AnimationLayer& layer) {
    return !layer.tracks.empty();
  });
  if (!layer_tracks && (!animation_clips_ || animation_clips_->clips.empty())) return base_animation_tracks();
  // Retargeted clips list what their last playback computed; computing happens while sampling.
  AnimationPlayedSources played;
  if (animation_clips_) {
    try {
      for (const auto& clip : animation_clips_->clips)
        if (clip.retarget_map)
          if (auto source = animation_clip_played_source(*this, clip, nullptr, false))
            played.push_back({clip.id, std::move(source)});
    } catch (...) {
      played.clear();
    }
  }
  return composed_animation_tracks_.get(animation_tracks_, animation_layers_, animation_clips_, played);
}

const AnimationLayer* Document::animation_layer_record_target(
    const Uuid& owner, std::string_view property) const noexcept {
  const auto family = animation_layer_channel_family(property);
  if (!animation_layer_view_.record || !family) return nullptr;
  const auto* layer = find_animation_layer(*animation_layer_view_.record);
  if (!layer || !animation_layer_contains(*this, *layer, owner) || !animation_layer_masks_in(*this, *layer, owner, property))
    return nullptr;
  return layer;
}

std::optional<double> Document::animation_layer_authored_value(
    const Uuid& owner, std::string_view property) const noexcept {
  const auto found = std::ranges::find_if(animation_layer_authored_values_, [&](const AnimationLayerReference& entry) {
    return entry.owner == owner && entry.property == property;
  });
  return found == animation_layer_authored_values_.end() ? std::nullopt : std::optional{found->value};
}

std::optional<Uuid> Document::add_animation_layer(const Uuid& root, std::string name) {
  if (!contains_node(root)) return std::nullopt;
  if (name.empty()) {
    const auto count = std::ranges::count(animation_layers(), root, &AnimationLayer::root);
    name = "Layer " + std::to_string(count + 1);
  }
  AnimationLayer layer;
  layer.id = make_uuid_v7();
  layer.root = root;
  layer.name = std::move(name);
  // A new layer holds every family on its root and everything inside it.
  layer.mask.push_back({root, true, kAnimationLayerAllFamilies});
  const auto id = layer.id;
  mutable_animation_layers().push_back(std::move(layer));
  mark_object_changed({root});
  return id;
}

bool Document::delete_animation_layer(const Uuid& id) {
  const auto* layer = find_animation_layer(id);
  if (!layer) return false;
  const auto owners = animation_layer_channel_owners(*layer);
  std::erase_if(mutable_animation_layers(), [&](const AnimationLayer& entry) { return entry.id == id; });
  // Its control channels go with it; the layer's id is never reused.
  std::erase_if(mutable_animation_tracks(), [&](const AnimationTrack& track) { return track.owner == id; });
  if (animation_layers_->empty()) animation_layers_.reset();
  // Clips placed on the layer go with it; their sources stay.
  prune_animation_clips();
  mark_object_changed(owners);
  return true;
}

bool Document::rename_animation_layer(const Uuid& id, std::string name) {
  if (name.empty() || !find_animation_layer(id)) return false;
  auto& layers = mutable_animation_layers();
  auto& layer = *std::ranges::find(layers, id, &AnimationLayer::id);
  if (layer.name == name) return true;
  layer.name = std::move(name);
  mark_changed({}, false);
  return true;
}

bool Document::set_animation_layer_weight(const Uuid& id, double weight) {
  const auto* layer = find_animation_layer(id);
  if (!layer || !std::isfinite(weight) || weight < 0.0 || weight > 1.0) return false;
  if (layer->weight == weight) return true;
  const auto owners = animation_layer_channel_owners(*layer);
  auto& layers = mutable_animation_layers();
  std::ranges::find(layers, id, &AnimationLayer::id)->weight = weight;
  mark_object_changed(owners);
  return true;
}

bool Document::set_animation_layer_enabled(const Uuid& id, bool enabled) {
  const auto* layer = find_animation_layer(id);
  if (!layer) return false;
  if (layer->enabled == enabled) return true;
  const auto owners = animation_layer_channel_owners(*layer);
  auto& layers = mutable_animation_layers();
  std::ranges::find(layers, id, &AnimationLayer::id)->enabled = enabled;
  mark_object_changed(owners);
  return true;
}

bool Document::set_animation_layer_blend(const Uuid& id, AnimationLayerBlend blend, bool rebase) {
  const auto* layer = find_animation_layer(id);
  if (!layer) return false;
  if (layer->blend == blend) return true;
  const auto owners = animation_layer_channel_owners(*layer);
  auto& edited = *std::ranges::find(mutable_animation_layers(), id, &AnimationLayer::id);
  // Switching to Additive measures each channel from its first key. Switching back keeps the
  // references unused, so they apply again if the layer returns to Additive.
  if (rebase && blend == AnimationLayerBlend::additive)
    for (auto& reference : edited.references) {
      const auto track = std::ranges::find_if(edited.tracks, [&](const AnimationTrack& entry) {
        return entry.owner == reference.owner && entry.property == reference.property;
      });
      if (track == edited.tracks.end() || track->keys.empty()) continue;
      if (const auto* value = std::get_if<double>(&track->keys.front().value)) reference.value = *value;
    }
  edited.blend = blend;
  mark_object_changed(owners);
  return true;
}

bool Document::set_animation_layer_mask(const Uuid& id, std::vector<AnimationLayerMaskEntry> mask) {
  const auto* layer = find_animation_layer(id);
  if (!layer) return false;
  for (std::size_t index = 0; index < mask.size(); ++index) {
    const auto& entry = mask[index];
    if (!contains_node(entry.owner) || !animation_layer_contains(*this, *layer, entry.owner) ||
        entry.families == 0 || (entry.families & ~kAnimationLayerAllFamilies) != 0)
      return false;
    for (std::size_t other = 0; other < index; ++other)
      if (mask[other].owner == entry.owner) return false;
  }
  if (layer->mask == mask) return true;
  const auto owners = animation_layer_channel_owners(*layer);
  std::ranges::find(mutable_animation_layers(), id, &AnimationLayer::id)->mask = std::move(mask);
  mark_object_changed(owners);
  return true;
}

bool Document::move_animation_layer(const Uuid& id, int direction) {
  const auto* layer = find_animation_layer(id);
  if (!layer || (direction != -1 && direction != 1)) return false;
  const auto root = layer->root;
  const auto owners = animation_layer_channel_owners(*layer);
  auto& layers = mutable_animation_layers();
  const auto at = static_cast<std::ptrdiff_t>(std::ranges::find(layers, id, &AnimationLayer::id) - layers.begin());
  // Order only matters among layers on the same root, so the move skips the others.
  for (auto other = at + direction; other >= 0 && other < static_cast<std::ptrdiff_t>(layers.size()); other += direction) {
    if (layers[static_cast<std::size_t>(other)].root != root) continue;
    auto moved_owners = owners;
    for (const auto& owner : animation_layer_channel_owners(layers[static_cast<std::size_t>(other)]))
      if (std::ranges::find(moved_owners, owner) == moved_owners.end()) moved_owners.push_back(owner);
    std::swap(layers[static_cast<std::size_t>(at)], layers[static_cast<std::size_t>(other)]);
    mark_object_changed(std::move(moved_owners));
    return true;
  }
  return false;
}

bool Document::zero_animation_layer_keys(const Uuid& id, double frame, AnimationInterpolation interpolation) {
  const auto* layer = find_animation_layer(id);
  if (!layer || layer->tracks.empty()) return false;
  // An Override layer has no value that adds nothing over time; it fades with Weight instead.
  if (animation_layer_blend_at(*this, *layer, frame) != AnimationLayerBlend::additive) return false;
  // Written on a copy, so one channel that cannot take a key here changes nothing.
  Document candidate = *this;
  for (const auto& track : layer->tracks) {
    const auto reference = std::ranges::find_if(layer->references, [&](const AnimationLayerReference& entry) {
      return entry.owner == track.owner && entry.property == track.property;
    });
    if (reference == layer->references.end() ||
        !candidate.upsert_stored_animation_key(track.id, frame, reference->value, interpolation)) return false;
  }
  *this = std::move(candidate);
  return true;
}

void Document::republish_animation_layers() {
  std::vector<Uuid> owners;
  for (const auto& layer : animation_layers())
    for (const auto& owner : animation_layer_channel_owners(layer))
      if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
  mark_object_changed(std::move(owners));
}

// After object removal: a layer without a root goes, and a removed object's channels with it.
void Document::prune_animation_layers() noexcept {
  if (!animation_layers_) return;
  const auto channel_gone = [&](const Uuid& owner) { return !contains_node(owner); };
  const auto stale = std::ranges::any_of(*animation_layers_, [&](const AnimationLayer& layer) {
    return channel_gone(layer.root) || std::ranges::any_of(layer.tracks, [&](const AnimationTrack& track) {
      return channel_gone(track.owner);
    }) || std::ranges::any_of(layer.mask, [&](const AnimationLayerMaskEntry& entry) { return channel_gone(entry.owner); });
  });
  if (!stale) return;
  std::vector<Uuid> removed;
  auto& layers = mutable_animation_layers();
  std::erase_if(layers, [&](const AnimationLayer& layer) {
    if (!channel_gone(layer.root)) return false;
    removed.push_back(layer.id);
    return true;
  });
  for (auto& layer : layers) {
    std::erase_if(layer.mask, [&](const AnimationLayerMaskEntry& entry) { return channel_gone(entry.owner); });
    std::erase_if(layer.tracks, [&](const AnimationTrack& track) { return channel_gone(track.owner); });
    std::erase_if(layer.references, [&](const AnimationLayerReference& entry) { return channel_gone(entry.owner); });
  }
  if (layers.empty()) animation_layers_.reset();
  if (!removed.empty())
    std::erase_if(mutable_animation_tracks(), [&](const AnimationTrack& track) {
      return std::ranges::find(removed, track.owner) != removed.end();
    });
}

// A deleted channel recaptures its reference if it is ever recorded again.
void Document::drop_unused_animation_layer_references() noexcept {
  if (!animation_layers_) return;
  const auto unused = [](const AnimationLayer& layer, const AnimationLayerReference& entry) {
    return std::ranges::none_of(layer.tracks, [&](const AnimationTrack& track) {
      return track.owner == entry.owner && track.property == entry.property;
    });
  };
  const auto any = std::ranges::any_of(*animation_layers_, [&](const AnimationLayer& layer) {
    return std::ranges::any_of(layer.references, [&](const auto& entry) { return unused(layer, entry); });
  });
  if (!any) return;
  for (auto& layer : mutable_animation_layers())
    std::erase_if(layer.references, [&](const auto& entry) { return unused(layer, entry); });
}

Document::ComposedAnimationTracks::ComposedAnimationTracks(const ComposedAnimationTracks& other) noexcept {
  const std::lock_guard lock(other.mutex_);
  tracks_ = other.tracks_;
  base_ = other.base_;
  layers_ = other.layers_;
  clips_ = other.clips_;
  played_ = other.played_;
}

Document::ComposedAnimationTracks& Document::ComposedAnimationTracks::operator=(
    const ComposedAnimationTracks& other) noexcept {
  if (this == &other) return *this;
  std::shared_ptr<const std::vector<AnimationTrack>> tracks;
  std::weak_ptr<std::vector<AnimationTrack>> base;
  std::weak_ptr<std::vector<AnimationLayer>> layers;
  std::weak_ptr<AnimationClipLibrary> clips;
  AnimationPlayedSources played;
  {
    const std::lock_guard lock(other.mutex_);
    tracks = other.tracks_;
    base = other.base_;
    layers = other.layers_;
    clips = other.clips_;
    played = other.played_;
  }
  const std::lock_guard lock(mutex_);
  tracks_ = std::move(tracks);
  base_ = std::move(base);
  layers_ = std::move(layers);
  clips_ = std::move(clips);
  played_ = std::move(played);
  return *this;
}

void Document::ComposedAnimationTracks::reset() noexcept {
  const std::lock_guard lock(mutex_);
  tracks_.reset();
  played_.clear();
}

const std::vector<AnimationTrack>& Document::ComposedAnimationTracks::get(
    const std::shared_ptr<std::vector<AnimationTrack>>& base,
    const std::shared_ptr<std::vector<AnimationLayer>>& layers,
    const std::shared_ptr<AnimationClipLibrary>& clips, const AnimationPlayedSources& played) const noexcept {
  const std::lock_guard lock(mutex_);
  const auto same = [](const auto& weak, const auto& strong) {
    return !weak.owner_before(strong) && !strong.owner_before(weak);
  };
  if (tracks_ && same(base_, base) && same(layers_, layers) && same(clips_, clips) && played_ == played)
    return *tracks_;
  try {
    auto combined = std::make_shared<std::vector<AnimationTrack>>(*base);
    if (layers)
      for (const auto& layer : *layers) combined->insert(combined->end(), layer.tracks.begin(), layer.tracks.end());
    // Clip tracks are listed in scene frames, so time-dependency scans read them like keys.
    if (clips) append_animation_clip_scene_tracks(*clips, *combined, played);
    tracks_ = std::move(combined);
    base_ = base;
    layers_ = layers;
    clips_ = clips;
    played_ = played;
    return *tracks_;
  } catch (...) {
    return *base;
  }
}

}  // namespace vecto::core
