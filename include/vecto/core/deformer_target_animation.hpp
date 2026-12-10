#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/reference_animation.hpp"

namespace vecto::core {

inline bool deformer_target_channel(std::string_view property) noexcept {
  return property == kDeformerTargets || property == kDeformerSpaceMode ||
      property == kWaveWaveform || property == kNoiseDirection || property == kSplineReference;
}

// Validate the conservative union of base and retained keys, including disabled
// tracks. Switching tracks on/off or changing their timing must remain safe.
inline bool valid_deformer_target_animation(const Document& document,
    const BendIntent& value) noexcept {
  bool material = deformer_targets_material(value.targets);
  if (const auto* track = document.find_base_animation_track(value.id, kDeformerTargets))
    for (const auto& key : track->keys) {
      const auto* text = std::get_if<std::string>(&key.value);
      const auto targets = text ? parse_deformer_targets(*text) : std::nullopt;
      if (!targets) return false;
      material |= deformer_targets_material(*targets);
    }
  if (!material) return true;
  if (!deformer_has_material_point_map(value) ||
      (value.kind == DeformerKind::spline &&
        (!value.spline || !is_curve_reference_source(document,*value.spline)))) return false;
  const auto compatible = [&](std::string_view property, auto parse, auto safe) {
    const auto* track = document.find_base_animation_track(value.id, property);
    if (!track) return true;
    for (const auto& key : track->keys) {
      const auto* text = std::get_if<std::string>(&key.value);
      const auto mode = text ? parse(*text) : std::nullopt;
      if (!mode || !safe(*mode)) return false;
    }
    return true;
  };
  if (value.kind == DeformerKind::wave &&
      (!compatible(kDeformerSpaceMode, parse_deformer_space_mode,
                   [](DeformerSpaceMode mode) { return mode != DeformerSpaceMode::along_curve; }) ||
       !compatible(kWaveWaveform, parse_wave_waveform,
                   [](WaveWaveform waveform) { return waveform != WaveWaveform::loop; }))) return false;
  if (value.kind == DeformerKind::noise &&
      !compatible(kNoiseDirection, parse_noise_direction,
                  [](NoiseDirection direction) { return direction == NoiseDirection::angle; })) return false;
  if (value.kind == DeformerKind::spline)
    if (const auto* track = document.find_base_animation_track(value.id, kSplineReference))
      for (const auto& key : track->keys) {
        const auto* text = std::get_if<std::string>(&key.value);
        if (!text || !is_curve_reference_source(document,Uuid{*text})) return false;
      }
  return true;
}

}  // namespace vecto::core
