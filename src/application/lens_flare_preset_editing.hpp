#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/lens_flare_presets.hpp"
#include <string>
#include <vector>

namespace vecto::core {
class Document;
// One Lens Flare FX's share of a preset (LF-3): its EffectProperties (look values,
// elements and groups with fresh IDs; for Replace also the light, the Lens Center and
// the occluder removal) and, for Replace, its Lens Flare tracks to delete first.
struct LensFlarePresetEdit final {
  EffectSelection target;
  EffectProperties properties;
  std::vector<Uuid> tracks;
};
// The edits of `values` in `mode` for every distinct listed FX of `document`; empty with
// `error` set when an FX is missing or not a Lens Flare, or a merge would exceed the
// element or group limit.
[[nodiscard]] std::vector<LensFlarePresetEdit> lens_flare_preset_edits(const Document&,
    const std::vector<EffectSelection>& effects, const LensFlarePresetValues& values, LensFlarePresetMode mode,
    std::string& error);
} // namespace vecto::core
