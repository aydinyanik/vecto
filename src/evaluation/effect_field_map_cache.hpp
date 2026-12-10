#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluated_effect.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
// Evaluator-owned FX parameter maps keyed by everything their raster reads. A scene
// rebuild (every physics or particle frame, or an edit elsewhere) reuses the maps of an
// unchanged Field stack instead of resampling it. Only self-contained procedural Fields
// qualify: Linear, Radial, Ellipse, Rectangle and Noise read nothing but their sampled
// intent and placement, and those of the qualifying Fields nested in their own layers, so
// Noise Speed, keyed settings or a moved Field at any depth change the key.
// begin_pass() drops the entries the previous rebuild neither reused nor stored.
class EffectFieldMapCache final {
 public:
  struct Key final {
    Uuid effect;
    EffectType type{};
    Rect bounds;
    AffineTransform world_to_owner;
    EvaluationQuality quality{};
    bool temporal_phase{};
    double sample_frame{};
    std::vector<EffectFieldTarget> targets;
    std::vector<FieldAssignment> layers;
    std::vector<std::pair<FieldIntent, AffineTransform>> fields;  // sampled intent, world placement; nested too
  };
  // Nullopt when a layer, at any depth, reads anything but its Field's own sampled intent and placement.
  // `placements`: the Instances the consumer is drawn for, which move the Fields inside their sources.
  [[nodiscard]] static std::optional<Key> key(const Document& document, const EvaluatedEffect& effect,
      std::span<const EffectFieldTarget> targets, std::span<const FieldAssignment> layers, Rect bounds,
      AffineTransform world_to_owner, EvaluationQuality quality, bool temporal_phase,
      const InstancePlacements* placements = nullptr);
  [[nodiscard]] const std::vector<EvaluatedEffect::ParameterMap>* find(const Key& key);
  void store(Key key, std::vector<EvaluatedEffect::ParameterMap> maps);
  void begin_pass();
  void clear() { entries_.clear(); }

 private:
  struct Entry final {
    Key key;
    std::vector<EvaluatedEffect::ParameterMap> maps;
    bool used{};
  };
  std::unordered_multimap<std::uint64_t, Entry> entries_;
};
}  // namespace vecto::core
