#include "skia_effect_cache_key.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <string>
#include <utility>

namespace vecto::renderer::detail {
// Solid paint has no world-space sampling. Its owner transform must not evict
// an object-local effect raster when the owner is merely translated.
bool ignores_mapping_world(const core::EvaluatedAppearanceEntry& entry) noexcept {
  return entry.material.type == core::FillMaterialType::solid &&
      !entry.blend_paint && !entry.path_length_material && entry.sdf_sources.empty();
}

std::vector<core::EvaluatedAppearanceEntry> effect_appearance_key(std::vector<core::EvaluatedAppearanceEntry> entries) {
  for (auto& entry : entries)
    if (ignores_mapping_world(entry)) entry.mapping_world = {};
  return entries;
}

// The members an effect raster key leaves out: scene captures and temporal histories.
// The source identity keys the raster without retaining whole temporal scene
// histories in every small cached image. Playback accounts those histories
// independently through its shared-allocation budget.
// FX that read their temporal samples only by offset from `temporal_frame`. Their
// temporal_identity stays the same while the samples at each offset do (echo_evaluator
// keep_temporal_identity), so the absolute frame is not part of their picture.
static bool relative_temporal_frame(const core::EvaluatedEffect& effect) noexcept {
  using core::EffectType;
  const auto type = effect.type;
  return effect.temporal_frame != 0 &&
      (type == EffectType::color_simplify || type == EffectType::edge_smoothing ||
       type == EffectType::ink_lines || type == EffectType::deflicker || type == EffectType::nan_cleanup);
}

void strip_effect_key(core::EvaluatedEffect& effect) {
  for (const auto member : kEffectSceneMembers) {
    (effect.*member).reset();
  }
  effect.lens_flare_occluder_scenes.clear();
  effect.temporal_samples = std::vector<core::EvaluatedTemporalSample>{};
  effect.temporal_motion = std::vector<core::EvaluatedTemporalTransform>{};
  effect.temporal_geometry.reset();
  effect.datamosh_source.reset();
  effect.datamosh_path.reset();
  if (relative_temporal_frame(effect)) effect.temporal_frame = 0;
}

std::vector<core::EvaluatedStyleProgram> effect_style_key(std::vector<core::EvaluatedStyleProgram> styles) {
  for (auto& style : styles) {
    style.entries = effect_appearance_key(std::move(style.entries));
    for (auto& effect : style.effects) strip_effect_key(effect);
  }
  return styles;
}

// Key comparisons match effect_*_key(live) == stored without deep-copying the
// live programs on every lookup. Stored keys are cache-owned, so a stripped
// field may be substituted temporarily and restored.
bool matches_appearance_key(core::EvaluatedAppearanceEntry& key,
                            const core::EvaluatedAppearanceEntry& entry) {
  if (!ignores_mapping_world(entry)) return key == entry;
  if (key.mapping_world != core::AffineTransform{}) return false;
  key.mapping_world = entry.mapping_world;
  const bool equal = key == entry;
  key.mapping_world = {};
  return equal;
}

bool matches_appearance_key(const std::vector<core::EvaluatedAppearanceEntry>& key,
                            const std::vector<core::EvaluatedAppearanceEntry>& entries) {
  if (key.size() != entries.size()) return false;
  for (std::size_t index = 0; index < key.size(); ++index)
    if (!matches_appearance_key(const_cast<core::EvaluatedAppearanceEntry&>(key[index]), entries[index]))
      return false;
  return true;
}

bool matches_style_key(const std::vector<core::EvaluatedStyleProgram>& key,
                       const std::vector<core::EvaluatedStyleProgram>& styles) {
  if (key.size() != styles.size()) return false;
  for (std::size_t index = 0; index < key.size(); ++index) {
    const auto& stored = key[index];
    const auto& style = styles[index];
    if (stored.tag != style.tag || stored.definition != style.definition ||
        stored.effects.size() != style.effects.size() ||
        !matches_appearance_key(stored.entries.view(), style.entries.view())) return false;
    for (std::size_t effect = 0; effect < style.effects.size(); ++effect) {
      const auto& live = style.effects[effect];
      const bool has_scene = std::ranges::any_of(kEffectSceneMembers, [&](const auto member) {
        return (live.*member) != nullptr;
      });
      if (!has_scene && live.temporal_samples.empty() && live.temporal_motion.empty() &&
          !live.temporal_geometry && !live.datamosh_source && live.lens_flare_occluder_scenes.empty() &&
          !relative_temporal_frame(live)) {
        if (!(stored.effects[effect] == live)) return false;
        continue;
      }
      // Temporal/masked effects are rarer; strip a copy exactly as effect_style_key does.
      auto stripped = live;
      strip_effect_key(stripped);
      if (!(stored.effects[effect] == stripped)) return false;
    }
  }
  return true;
}

bool matches_style_prefix(const std::vector<core::EvaluatedStyleProgram>& key,
                          const std::vector<core::EvaluatedStyleProgram>& styles) {
  if (key.size() != 1 || styles.size() != 1) return false;
  const auto& stored = key.front();
  const auto& style = styles.front();
  if (stored.tag != style.tag || stored.definition != style.definition ||
      stored.effects.size() >= style.effects.size() ||
      !matches_appearance_key(stored.entries.view(), style.entries.view())) return false;
  for (std::size_t index = 0; index < stored.effects.size(); ++index) {
    auto stripped = style.effects[index];
    strip_effect_key(stripped);
    if (!(stored.effects[index] == stripped)) return false;
  }
  return true;
}

std::size_t first_changed_effect(const std::vector<core::EvaluatedStyleProgram>& key,
                                 const std::vector<core::EvaluatedStyleProgram>& styles) {
  if (key.size() != 1 || styles.size() != 1) return 0;
  const auto& stored = key.front();
  const auto& style = styles.front();
  if (stored.tag != style.tag || stored.definition != style.definition ||
      !matches_appearance_key(stored.entries.view(), style.entries.view())) return 0;
  const auto count = std::min(stored.effects.size(), style.effects.size());
  for (std::size_t index = 0; index < count; ++index) {
    auto stripped = style.effects[index];
    strip_effect_key(stripped);
    if (!(stored.effects[index] == stripped)) return index;
  }
  return count;
}

std::string style_key_difference(const std::vector<core::EvaluatedStyleProgram>& key,
                                 const std::vector<core::EvaluatedStyleProgram>& styles) {
  if (key.size() != styles.size()) return "style_count";
  // Members that commonly differ between evaluations of unchanged settings. When one of
  // them alone accounts for the difference it is named; otherwise "settings".
  using Fx = core::EvaluatedEffect;
  using Member = std::pair<const char*, void (*)(Fx&, const Fx&)>;
  static const std::array<Member, 11> kMembers{{
      {"enabled", [](Fx& to, const Fx& from) { to.enabled = from.enabled; }},
      {"temporal_identity", [](Fx& to, const Fx& from) { to.temporal_identity = from.temporal_identity; }},
      {"temporal_frame", [](Fx& to, const Fx& from) { to.temporal_frame = from.temporal_frame; }},
      {"temporal_ready", [](Fx& to, const Fx& from) { to.temporal_ready = from.temporal_ready; }},
      {"parameter_maps", [](Fx& to, const Fx& from) { to.parameter_maps = from.parameter_maps; }},
      {"mask_display_scene", [](Fx& to, const Fx& from) { to.mask_display_scene = from.mask_display_scene; }},
      {"fx_graph", [](Fx& to, const Fx& from) { to.fx_graph = from.fx_graph; }},
      {"fx_graph_input", [](Fx& to, const Fx& from) { to.fx_graph_input = from.fx_graph_input; }},
      {"graph_fields", [](Fx& to, const Fx& from) { to.graph_fields = from.graph_fields; }},
      {"crosshatch_motion", [](Fx& to, const Fx& from) { to.crosshatch_motion = from.crosshatch_motion; }},
      {"warning", [](Fx& to, const Fx& from) { to.warning = from.warning; }}}};
  for (std::size_t index = 0; index < key.size(); ++index) {
    const auto& stored = key[index];
    const auto& style = styles[index];
    const auto at = "style" + std::to_string(index);
    if (stored.tag != style.tag || stored.definition != style.definition) return at + ".tag";
    if (stored.effects.size() != style.effects.size()) return at + ".effect_count";
    if (!matches_appearance_key(stored.entries.view(), style.entries.view())) return at + ".entries";
    for (std::size_t effect = 0; effect < style.effects.size(); ++effect) {
      auto stripped = style.effects[effect];
      strip_effect_key(stripped);
      const auto& cached = stored.effects[effect];
      if (cached == stripped) continue;
      auto reason = at + ".fx" + std::to_string(effect) + "." + std::string(core::effect_type_name(stripped.type));
      for (const auto& [name, copy] : kMembers) {
        auto probe = stripped;
        copy(probe, cached);
        if (probe == cached) return reason + "." + name;
      }
      return reason + ".settings";
    }
  }
  return "equal";
}

} // namespace vecto::renderer::detail
