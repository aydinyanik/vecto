#pragma once
#include "vecto/core/evaluator.hpp"
#include <array>
#include <string>

namespace vecto::renderer::detail {
// Scene identities replace these retained pointers in effect raster keys.
inline constexpr std::array kEffectSceneMembers{
    &core::EvaluatedEffect::mask_scene,
    &core::EvaluatedEffect::lens_scene,
    &core::EvaluatedEffect::fx_reference_scene,
    &core::EvaluatedEffect::image_source_scene,
    &core::EvaluatedEffect::st_map_scene,
    &core::EvaluatedEffect::texture_scene,
    &core::EvaluatedEffect::focus_blur_depth_scene,
    &core::EvaluatedEffect::surface_scene,
    &core::EvaluatedEffect::surface_reflection_scene,
    &core::EvaluatedEffect::light_wrap_scene,
    &core::EvaluatedEffect::tone_matte_scene,
    &core::EvaluatedEffect::refine_matte_keep_scene,
    &core::EvaluatedEffect::refine_matte_remove_scene,
    &core::EvaluatedEffect::keyer_plate_scene,
    &core::EvaluatedEffect::keyer_solid_scene,
    &core::EvaluatedEffect::keyer_garbage_scene,
    &core::EvaluatedEffect::transition_scene,
    &core::EvaluatedEffect::lens_flare_dirt_scene};

bool ignores_mapping_world(const core::EvaluatedAppearanceEntry&) noexcept;
std::vector<core::EvaluatedAppearanceEntry> effect_appearance_key(std::vector<core::EvaluatedAppearanceEntry>);
void strip_effect_key(core::EvaluatedEffect&);
std::vector<core::EvaluatedStyleProgram> effect_style_key(std::vector<core::EvaluatedStyleProgram>);
bool matches_appearance_key(core::EvaluatedAppearanceEntry&, const core::EvaluatedAppearanceEntry&);
bool matches_appearance_key(const std::vector<core::EvaluatedAppearanceEntry>&, const std::vector<core::EvaluatedAppearanceEntry>&);
bool matches_style_key(const std::vector<core::EvaluatedStyleProgram>&, const std::vector<core::EvaluatedStyleProgram>&);
// Stage prefix rasters (one style program): whether a key holding the first k FX equals the
// live program's first k, and the index of the first FX in which a key and the live
// program differ (the shorter length when one is the head of the other).
bool matches_style_prefix(const std::vector<core::EvaluatedStyleProgram>& key,
                          const std::vector<core::EvaluatedStyleProgram>& styles);
std::size_t first_changed_effect(const std::vector<core::EvaluatedStyleProgram>& key,
                                 const std::vector<core::EvaluatedStyleProgram>& styles);
// Interaction trace: where a cached style key first differs from live styles, such as
// "style0.fx1.crosshatch.temporal_identity".
std::string style_key_difference(const std::vector<core::EvaluatedStyleProgram>& key,
                                 const std::vector<core::EvaluatedStyleProgram>& styles);
}
