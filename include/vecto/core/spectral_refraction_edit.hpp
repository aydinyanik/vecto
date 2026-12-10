#pragma once
#include "vecto/core/spectral_refraction.hpp"

namespace vecto::core {
struct EffectEntry;
// The source must be a selected effect. Per-light correspondence is by authored
// ordinal only when both lists have the same size; IDs never migrate to another FX.
[[nodiscard]] const EffectEntry* spectral_refraction_edit_source(
    std::span<const EffectEntry* const>, const SpectralRefractionPatch&) noexcept;
[[nodiscard]] bool map_spectral_refraction_patch(const EffectEntry& source, const EffectEntry& target,
    const SpectralRefractionPatch&, SpectralRefractionPatch& mapped);
}
