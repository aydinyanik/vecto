#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/animation.hpp"
#include <string_view>

namespace vecto::core {
class Document;
struct EvaluatedScene;
// Creation-only seeding in the evaluated input frame; never called by load, sample or refresh.
[[nodiscard]] bool initialize_spectral_refraction_lights(Document&, const EvaluatedScene&,
    const std::vector<Uuid>& created, std::optional<Uuid> preferred_owner);
[[nodiscard]] bool spectral_refraction_color_only(const EffectProperties&);
// Base-write path for shared color commands; the caller owns track/Auto Key routing.
[[nodiscard]] bool set_spectral_refraction_color_base(Document&, const EffectSelection&, std::string_view field, Color);
[[nodiscard]] std::optional<std::vector<AnimationSample>> spectral_refraction_color_values(
    const Document&, const std::vector<EffectSelection>&, const SpectralRefractionPatch&, bool preserve_alpha);
[[nodiscard]] bool stage_spectral_refraction_animation(Document& candidate, const Document& source,
    const std::vector<EffectSelection>&, const SpectralRefractionPatch&, bool auto_key,
    double frame, AnimationInterpolation);
}
