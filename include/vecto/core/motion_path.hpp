#pragma once

#include "vecto/core/animation.hpp"
#include "vecto/core/animation_motion_features.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/transform_prefix.hpp"
#include <array>
#include <chrono>
#include <map>
#include <memory>
#include <memory_resource>
#include <stop_token>

namespace vecto::core {

struct MotionPathSample final {
  double frame{};
  Point world;
  bool valid{}, break_before{}, timing_dot{};
  std::vector<TrackKeyRef> keys;
};

struct MotionPath final {
  Uuid owner;
  MotionPathRange range;
  double cadence{};
  bool clipped_start{}, clipped_end{}, stationary{true}, limited{};
  std::vector<MotionPathSample> samples;
};

// This cache contains only transform dependencies. Geometry, appearances, physics
// and generated occurrences are never evaluated to inspect an authoritative pivot.
class MotionPathCache final {
 public:
  // Optional coarse sampling boundaries; never probe clocks per sampled frame.
  struct SamplingProfile final {
    std::array<std::int64_t, 4> stage_end_ns{};
    void mark(std::size_t stage) {
      stage_end_ns[stage] = std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count();
    }
  };
  // One layer's keys on a transform channel, with what scales them.
  struct LayerChannel final {
    AnimationTrack track;
    double reference{};
    double weight{1.0};
    bool enabled{true};
    std::optional<AnimationTrack> weight_track;
    std::optional<AnimationTrack> enabled_track;
    friend bool operator==(const LayerChannel&, const LayerChannel&) = default;
  };
  struct Dependency final {
    Uuid owner;
    TransformIntent transform;
    std::vector<AnimationTrack> tracks;
    std::vector<LayerChannel> layer_channels{};
    friend bool operator==(const Dependency&, const Dependency&) = default;
  };
  struct Input final {
    Uuid owner;
    AffineTransform artboard;
    std::vector<Dependency> chain;
    bool unavailable{};
    friend bool operator==(const Input&, const Input&) = default;
  };

  struct LocalSample final {
    AffineTransform matrix;
    Point origin;
  };

  // One overlay update owns this scratch cache. Binding compares complete intent
  // once per path, never once per probe. Capacity exhaustion only disables reuse.
  class SharedSamples final {
   public:
    explicit SharedSamples(std::pmr::memory_resource* upstream = std::pmr::get_default_resource(),
        std::pmr::pool_options options = {}) : sample_pool_(options, upstream) {}
    struct Entry final {
      Dependency dependency;
      std::pmr::map<double, std::optional<LocalSample>> samples;
    };
    [[nodiscard]] std::vector<Entry*> bind(const Input& input) {
      std::vector<Entry*> result;
      for (const auto& dependency : input.chain) {
        auto it = entries_.find(dependency.owner.text());
        if (it == entries_.end() && entries_.size() < 128)
          it = entries_.emplace(dependency.owner.text(), Entry{dependency,
              std::pmr::map<double, std::optional<LocalSample>>{&sample_pool_}}).first;
        if (it == entries_.end()) { result.push_back(nullptr); continue; }
        if (it->second.dependency != dependency) {
          retained_ -= it->second.samples.size();
          it->second.samples.clear();
          it->second.dependency = dependency;
        }
        result.push_back(&it->second);
      }
      return result;
    }
    [[nodiscard]] std::optional<LocalSample> sample(
        const Dependency& dependency, Entry* entry, double frame) {
      // Static dependencies need only one sample, including across different ranges.
      const double at = dependency.tracks.empty() ? 0.0 : frame;
      decltype(Entry::samples)::iterator hint{};
      if (entry) {
        hint = entry->samples.lower_bound(at);
        if (hint != entry->samples.end() && !(at < hint->first)) {
          ++hits_; return hint->second;
        }
      }
      ++evaluations_;
      const auto result = MotionPathCache::local_sample(dependency, at);
      if (entry && retained_ < 32768) {
        // Reuse the miss position rather than searching the same tree twice.
        entry->samples.emplace_hint(hint, at, result); ++retained_;
      }
      return result;
    }
    [[nodiscard]] std::size_t retained_count() const noexcept { return retained_; }
    [[nodiscard]] std::uint64_t evaluation_count() const noexcept { return evaluations_; }
    [[nodiscard]] std::uint64_t hit_count() const noexcept { return hits_; }
    [[nodiscard]] std::pmr::pool_options pool_options() const noexcept { return sample_pool_.options(); }
   private:
    // Scratch-local chunks replace one heap allocation per frame. Clearing an
    // invalidated dependency recycles its nodes; destruction releases all chunks.
    // Declare the pool first so every entry is destroyed before its allocator.
    std::pmr::unsynchronized_pool_resource sample_pool_;
    std::map<std::string, Entry> entries_;
    std::size_t retained_{};
    std::uint64_t evaluations_{}, hits_{};
  };

  // Copies of the layer data a path needs, because resolving runs away from the document.
  [[nodiscard]] static std::vector<LayerChannel> layer_channels(const Document& document, const Uuid& owner) {
    std::vector<LayerChannel> channels;
    const auto& solo = document.animation_layer_view().solo;
    for (const auto& layer : document.animation_layers()) {
      if (solo && *solo != layer.id) continue;
      for (const auto& track : layer.tracks) {
        if (track.owner != owner || !track.enabled || track.keys.empty()) continue;
        const auto reference = std::ranges::find_if(layer.references, [&](const AnimationLayerReference& entry) {
          return entry.owner == owner && entry.property == track.property;
        });
        if (reference == layer.references.end()) continue;
        LayerChannel channel{track, reference->value, layer.weight, layer.enabled, {}, {}};
        if (const auto* weight = document.find_base_animation_track(layer.id, kAnimationLayerWeight);
            weight && weight->enabled) channel.weight_track = *weight;
        if (const auto* enabled = document.find_base_animation_track(layer.id, kAnimationLayerEnabled);
            enabled && enabled->enabled) channel.enabled_track = *enabled;
        channels.push_back(std::move(channel));
      }
    }
    return channels;
  }

  [[nodiscard]] static std::optional<double> layer_contribution(const LayerChannel& channel, double frame) {
    bool enabled = channel.enabled;
    if (channel.enabled_track)
      if (const auto sampled = sample_track(*channel.enabled_track, frame))
        if (const auto* value = std::get_if<bool>(&*sampled)) enabled = *value;
    if (!enabled) return 0.0;
    double weight = channel.weight;
    if (channel.weight_track)
      if (const auto sampled = sample_track(*channel.weight_track, frame))
        if (const auto* value = std::get_if<double>(&*sampled)) weight = std::clamp(*value, 0.0, 1.0);
    const auto sampled = sample_track(channel.track, frame);
    const auto* value = sampled ? std::get_if<double>(&*sampled) : nullptr;
    if (!value || !std::isfinite(*value)) return std::nullopt;
    return weight * (*value - channel.reference);
  }

  [[nodiscard]] static Input input(const Document& document, const Uuid& owner) {
    Input result; result.owner = owner;
    std::size_t key_count{};
    if (const auto* board = document.owning_artboard(owner))
      result.artboard = affine_from(board->transform);
    for (std::optional<Uuid> id = owner; id; id = document.parent_of(*id)) {
      if (result.chain.size() == 64) { result.unavailable = true; return result; }
      const auto* transform = document.transform_of(*id);
      if (!transform) { result.chain.clear(); return result; }
      Dependency dependency{*id, *transform, {}};
      dependency.layer_channels = layer_channels(document, *id);
      for (const auto& channel : dependency.layer_channels) key_count += channel.track.keys.size();
      for (const auto& track : document.base_animation_tracks()) {
        if (track.owner != *id || !track.enabled || track.keys.empty()) continue;
        if (track.property.starts_with("transform.") &&
            animatable_property_type(document, *id, track.property) == AnimationValueType::number) {
          if (track.keys.size() > 4096-key_count) { result.unavailable = true; return result; }
          key_count += track.keys.size();
          dependency.tracks.push_back(track);
        }
      }
      result.chain.push_back(std::move(dependency));
    }
    std::ranges::reverse(result.chain);
    return result;
  }

  // Validate a captured dependency chain without copying its authored keys.
  // Compare intent, not revisions: undo/audition branches can share a revision.
  // Unavailable/empty inputs conservatively take the ordinary capture path.
  [[nodiscard]] static bool input_matches(const Document& document, const Input& captured) {
    if (captured.unavailable || captured.chain.empty()) return false;
    AffineTransform artboard;
    if (const auto* board = document.owning_artboard(captured.owner))
      artboard = affine_from(board->transform);
    if (artboard != captured.artboard) return false;
    std::size_t remaining = captured.chain.size();
    for (std::optional<Uuid> id = captured.owner; id; id = document.parent_of(*id)) {
      if (!remaining) return false;
      const auto& dependency = captured.chain[--remaining];
      const auto* transform = document.transform_of(*id);
      if (dependency.owner != *id || !transform || dependency.transform != *transform) return false;
      if (dependency.layer_channels != layer_channels(document, *id)) return false;
      std::size_t track_index{};
      for (const auto& track : document.base_animation_tracks()) {
        if (track.owner != *id || !track.enabled || track.keys.empty()) continue;
        if (track.property.starts_with("transform.") &&
            animatable_property_type(document, *id, track.property) == AnimationValueType::number) {
          if (track_index == dependency.tracks.size() ||
              dependency.tracks[track_index++] != track) return false;
        }
      }
      if (track_index != dependency.tracks.size()) return false;
    }
    return remaining == 0;
  }

  [[nodiscard]] static std::optional<LocalSample> local_sample(
      const Dependency& dependency, double frame) {
      auto transform = dependency.transform;
      for (const auto& track : dependency.tracks) {
        const auto value = sample_track(track, frame);
        const auto* number = value ? std::get_if<double>(&*value) : nullptr;
        if (!number || !std::isfinite(*number)) return std::nullopt;
        if (auto* prefix = transform_prefix_target(transform, track.property)) {
          if (!retain_transform_prefix_affine(*prefix)) return std::nullopt;
          *transform_prefix_channel(*prefix,
              std::string_view(track.property).substr(kTransformPrefix.size() + 37)) = *number;
        } else {
          auto* channel = transform_prefix_channel(transform,
              std::string_view(track.property).substr(10));
          if (!channel) return std::nullopt;
          *channel = *number;
          transform.affine.reset();
        }
      }
      for (const auto& channel : dependency.layer_channels) {
        const auto contribution = layer_contribution(channel, frame);
        auto* value = transform_prefix_channel(transform, std::string_view(channel.track.property).substr(10));
        if (!contribution || !value) return std::nullopt;
        *value += *contribution;
        transform.affine.reset();
      }
      return LocalSample{affine_from(transform), transform.origin};
  }

  [[nodiscard]] static std::optional<Point> pivot(const Input& input, double frame,
      SharedSamples* shared = nullptr, std::span<SharedSamples::Entry* const> entries = {}) {
    if (input.chain.empty() || input.unavailable) return std::nullopt;
    auto world = input.artboard;
    Point origin;
    for (std::size_t i = 0; i < input.chain.size(); ++i) {
      const auto& dependency = input.chain[i];
      const auto local = shared ? shared->sample(dependency,
          i < entries.size() ? entries[i] : nullptr, frame) : local_sample(dependency, frame);
      if (!local) return std::nullopt;
      world = compose(world, local->matrix);
      origin = local->origin;
    }
    const auto result = transform_point(world, origin);
    return std::isfinite(result.x) && std::isfinite(result.y)
        ? std::optional{result} : std::nullopt;
  }

  [[nodiscard]] static std::optional<MotionPathRange> range_for(const Input& next,
      double frame, std::optional<MotionPathRange> selected = {}) {
    if (selected) return selected;
    std::vector<double> times;
    double tail = -1e9;
    const auto gather = [&](const Dependency& dependency, const AnimationTrack& track) {
      if (dependency.owner == next.owner &&
          (track.property == kTransformRotation || track.property == kTransformScaleX ||
           track.property == kTransformScaleY)) return;
      for (std::size_t i = 0; i < track.keys.size(); ++i) {
        times.push_back(track.keys[i].frame);
        tail = std::max(tail, animation_tail_end(track, i));
      }
    };
    for (const auto& dependency : next.chain) {
      for (const auto& track : dependency.tracks) gather(dependency, track);
      for (const auto& channel : dependency.layer_channels) gather(dependency, channel.track);
    }
    std::ranges::sort(times);
    times.erase(std::unique(times.begin(), times.end()), times.end());
    return motion_path_auto_range(times, frame, tail);
  }

  // Preview preserves range, dot identities and authored markers; idle refinement
  // restores the existing full sampling floor. Cancellation never publishes a cache.
  [[nodiscard]] std::shared_ptr<const MotionPath> resolve(const Input& next, double frame,
      double fps, std::optional<MotionPathRange> selected = {}, std::size_t dot_budget = 100,
      SharedSamples* shared = nullptr, bool preview = false, std::stop_token stop = {},
      SamplingProfile* profile = nullptr) {
    if (stop.stop_requested()) return {};
    if (next.unavailable) {
      auto unavailable = std::make_shared<MotionPath>(); unavailable->owner = next.owner;
      unavailable->limited = true; unavailable->stationary = false;
      path_ = std::move(unavailable); input_ = next; return path_;
    }
    const auto range = range_for(next, frame, selected);
    if (!range || range->last <= range->first) { path_.reset(); input_ = next; return {}; }
    const double cadence = motion_path_dot_cadence(*range, fps, dot_budget);
    if (path_ && input_ == next && path_->range == *range && path_->cadence == cadence &&
        (preview || refined_)) return path_;
    const auto entries = shared ? shared->bind(next) : std::vector<SharedSamples::Entry*>{};
    auto path = std::make_shared<MotionPath>(); path->owner = next.owner;
    path->range = *range; path->cadence = cadence;
    for (const auto& dependency : next.chain) for (const auto& track : dependency.tracks) {
      if (dependency.owner == next.owner &&
          (track.property == kTransformRotation || track.property == kTransformScaleX ||
           track.property == kTransformScaleY)) continue;
      for (std::size_t i = 0; i < track.keys.size(); ++i) {
        path->clipped_start |= range->first > track.keys[i].frame;
        path->clipped_end |= range->last < std::max(track.keys[i].frame, animation_tail_end(track, i));
      }
    }
    if (profile) profile->mark(0); // Input/cache lookup, binding and range metadata.
    std::map<double, MotionPathSample> samples;
    const auto add = [&](double at) -> MotionPathSample& {
      auto [it, inserted] = samples.try_emplace(at);
      if (inserted) {
        ++sample_count_;
        const auto point = pivot(next, at, shared, entries);
        it->second.frame = at; it->second.valid = point.has_value();
        if (point) it->second.world = *point;
      }
      return it->second;
    };
    add(range->first); add(range->last);
    for (double at = std::ceil(range->first / cadence) * cadence;
         at <= range->last; at += cadence) add(at).timing_dot = true;
    for (const auto& dependency : next.chain) for (const auto& track : dependency.tracks) {
      for (std::size_t i = 0; i < track.keys.size(); ++i) {
        if (stop.stop_requested()) return {};
        const auto& key = track.keys[i];
        if (key.frame < range->first || key.frame > range->last) continue;
        add(key.frame).keys.push_back({track.id, key.id});
        if (i && track.keys[i-1].interpolation == AnimationInterpolation::step &&
            !track.keys[i-1].procedure && !track.keys[i-1].departure_procedure) {
          add(key.frame).break_before = true;
          if (key.frame > range->first) add(std::nextafter(key.frame, range->first));
        }
      }
    }
    constexpr std::size_t maximum_samples = 8192;
    // Pin procedural events before the uniform floor: a short impact/oscillation
    // can otherwise fall entirely between probes in a long display window.
    // These samples are neither timing dots nor authored key markers.
    for (const auto& dependency : next.chain) for (const auto& track : dependency.tracks) {
      for (std::size_t i = 0; i + 1 < track.keys.size(); ++i) {
        if (stop.stop_requested()) return {};
        if ((!track.keys[i].procedure && !track.keys[i].departure_procedure) ||
            track.keys[i].frame > range->last ||
            std::max(track.keys[i+1].frame, animation_tail_end(track, i)) < range->first) continue;
        visit_animation_motion_features(track, i, [&](double at, bool, bool) {
          if (at < range->first || at > range->last || samples.contains(at)) return;
          if (samples.size() >= maximum_samples) { path->limited = true; return; }
          add(at);
        });
      }
    }
    if (profile) profile->mark(1); // Endpoints, dots, keys, Step and procedural events.
    // Quarter-frame probes establish an interactive floor, while recursive
    // midpoint refinement preserves world-space bends between feature samples.
    const double stride = std::max(preview ? 1.0 : 0.25,
        (range->last - range->first) / (preview ? 256.0 : 2048.0));
    for (double at = range->first + stride; at < range->last; at += stride) {
      if (stop.stop_requested()) return {};
      if (samples.contains(at)) continue;
      if (samples.size() >= maximum_samples) { path->limited = true; break; }
      add(at);
    }
    if (profile) profile->mark(2); // Uniform sampling floor.
    const int passes = preview ? 2 : 8;
    for (int pass = 0; pass < passes && samples.size() < maximum_samples; ++pass) {
      std::vector<double> refine;
      for (auto left = samples.begin(), right = std::next(left); right != samples.end(); ++left, ++right) {
        if (stop.stop_requested()) return {};
        if (!left->second.valid || !right->second.valid || right->second.break_before) continue;
        const double middle = (left->first + right->first) * 0.5;
        if (middle == left->first || middle == right->first) continue;
        const auto point = pivot(next, middle, shared, entries); ++sample_count_;
        const auto a = left->second.world, b = right->second.world;
        if (!point || std::hypot(point->x - (a.x+b.x)*0.5, point->y - (a.y+b.y)*0.5) > 0.1)
          refine.push_back(middle);
      }
      if (refine.empty()) break;
      if (pass == passes - 1) path->limited = true;
      for (double at : refine) {
        if (samples.size() >= maximum_samples) { path->limited = true; break; }
        add(at);
      }
    }
    if (profile) profile->mark(3); // Adaptive midpoint sampling.
    std::optional<Point> first;
    path->samples.reserve(samples.size());
    for (auto& [at, sample] : samples) {
      if (sample.valid) {
        if (!first) first = sample.world;
        else if (std::hypot(sample.world.x-first->x, sample.world.y-first->y) > 1e-7) path->stationary = false;
      }
      path->samples.push_back(std::move(sample));
    }
    // Unqualified sampling must remain visible in the existing status readout,
    // even when the retained probes happen to coincide at a stationary point.
    if (path->limited) path->stationary = false;
    if (stop.stop_requested()) return {};
    input_ = next; refined_ = !preview;
    ++build_count_; path_ = std::move(path); return path_;
  }

  [[nodiscard]] std::uint64_t build_count() const noexcept { return build_count_; }
  [[nodiscard]] std::uint64_t sample_count() const noexcept { return sample_count_; }
 private:
  Input input_;
  std::shared_ptr<const MotionPath> path_;
  bool refined_{};
  std::uint64_t build_count_{}, sample_count_{};
};

}  // namespace vecto::core
