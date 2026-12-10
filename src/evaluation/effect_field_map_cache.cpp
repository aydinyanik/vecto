#include "effect_field_map_cache.hpp"
#include "effector_field_evaluator.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/time_field_dependencies.hpp"

#include <algorithm>
#include <bit>
#include <functional>

namespace vecto::core {
namespace {
bool same_targets(std::span<const EffectFieldTarget> a, std::span<const EffectFieldTarget> b) noexcept {
  return std::ranges::equal(a, b, [](const EffectFieldTarget& x, const EffectFieldTarget& y) {
    return x.property == y.property && x.base == y.base && x.minimum == y.minimum && x.maximum == y.maximum &&
        x.neutral == y.neutral && x.logarithmic_mask == y.logarithmic_mask;
  });
}

bool same_key(const EffectFieldMapCache::Key& a, const EffectFieldMapCache::Key& b) {
  return a.effect == b.effect && a.type == b.type && a.bounds == b.bounds && a.world_to_owner == b.world_to_owner &&
      a.quality == b.quality && a.temporal_phase == b.temporal_phase && a.sample_frame == b.sample_frame && same_targets(a.targets, b.targets) &&
      a.layers == b.layers && a.fields == b.fields;
}

std::uint64_t hash_key(const EffectFieldMapCache::Key& key) noexcept {
  std::uint64_t hash = std::hash<Uuid>{}(key.effect);
  const auto mix = [&hash](double value) {
    hash ^= std::bit_cast<std::uint64_t>(value) + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
  };
  for (const double value : {key.bounds.x, key.bounds.y, key.bounds.width, key.bounds.height,
                             key.world_to_owner.a, key.world_to_owner.b, key.world_to_owner.c,
                             key.world_to_owner.d, key.world_to_owner.tx, key.world_to_owner.ty})
    mix(value);
  mix(double(key.quality));
  return hash;
}

// Fields whose value at a point depends only on their sampled intent and placement.
bool self_contained(FieldKind kind) noexcept {
  return kind == FieldKind::linear || kind == FieldKind::radial || kind == FieldKind::ellipse ||
      kind == FieldKind::rectangle || kind == FieldKind::noise;
}

// Every source a stack reads, including the Fields nested in its sources' own layers. False when
// one of them reads anything but its own sampled intent and placement.
bool collect_sources(const Document& document, std::span<const FieldAssignment> layers, std::size_t depth,
    const InstancePlacements* placements, EffectFieldMapCache::Key& key) {
  if (depth > kMaxTimeFieldDepth) return false;
  for (const auto& layer : layers) {
    // Echo reads earlier frames.
    if (layer.kind == FieldLayerKind::echo) return false;
    if (layer.kind != FieldLayerKind::source) continue;
    const auto* field = document.find_field(layer.field_id);
    const auto world = document.world_matrix(layer.field_id);
    if (!field || !world || !self_contained(field->kind)) return false;
    // The placement the Field is sampled at: moved with an Instance holding it.
    const auto placement = instance_field_placement(document, placements, layer.field_id);
    key.fields.emplace_back(*field, placement ? compose(*placement, *world) : *world);
    if (!collect_sources(document, field->fields, depth + 1, placements, key)) return false;
  }
  return true;
}
}  // namespace

std::optional<EffectFieldMapCache::Key> EffectFieldMapCache::key(const Document& document,
    const EvaluatedEffect& effect, std::span<const EffectFieldTarget> targets,
    std::span<const FieldAssignment> layers, Rect bounds, AffineTransform world_to_owner,
    EvaluationQuality quality, bool temporal_phase, const InstancePlacements* placements) {
  Key key{effect.effect, effect.type, bounds, world_to_owner, quality, temporal_phase, 0,
          {targets.begin(), targets.end()}, {layers.begin(), layers.end()}, {}};
  if (!collect_sources(document, layers, 0, placements, key)) return std::nullopt;
  return key;
}

const std::vector<EvaluatedEffect::ParameterMap>* EffectFieldMapCache::find(const Key& key) {
  const auto [begin, end] = entries_.equal_range(hash_key(key));
  for (auto it = begin; it != end; ++it)
    if (same_key(it->second.key, key)) {
      it->second.used = true;
      return &it->second.maps;
    }
  return nullptr;
}

void EffectFieldMapCache::store(Key key, std::vector<EvaluatedEffect::ParameterMap> maps) {
  const auto hash = hash_key(key);
  const auto [begin, end] = entries_.equal_range(hash);
  for (auto it = begin; it != end; ++it)
    if (same_key(it->second.key, key)) {
      it->second = {std::move(key), std::move(maps), true};
      return;
    }
  entries_.emplace(hash, Entry{std::move(key), std::move(maps), true});
}

void EffectFieldMapCache::begin_pass() {
  std::erase_if(entries_, [](auto& entry) { return !std::exchange(entry.second.used, false); });
}

// The published scene reuses unchanged static Field maps; captures resample their own.
EffectFieldMapCache* RectangleEvaluator::bind_scene_effect_fields(const Document& document, EvaluatedScene& scene,
                                                                  bool capture) {
  if (!capture && !effect_field_maps_) effect_field_maps_ = std::make_shared<EffectFieldMapCache>();
  auto* cache = capture ? nullptr : effect_field_maps_.get();
  if (cache) cache->begin_pass();
  for (auto& item : scene.items) bind_effect_fields(eval_context(), document, item, scene.quality, false, cache);
  return cache;
}
}  // namespace vecto::core
