#include "vecto/core/display_effect.hpp"
#include <cmath>
namespace vecto::core {
void apply_display_patch(DisplaySettings& value, const DisplayPatch& patch) {
  for (const auto& field : kDisplayParameters)
    if (const auto& edit=patch.*field.patch) value.*field.member=*edit;
  if(patch.seed) value.seed=*patch.seed;
  if(patch.layout) value.layout=*patch.layout;
  if(patch.space) value.space=*patch.space;
  if(patch.sampling) value.sampling=*patch.sampling;
}
bool valid_display(const DisplaySettings& value) noexcept {
  if(display_name(value.layout).empty() || display_name(value.space).empty() || display_name(value.sampling).empty() ||
      value.seed<0 || value.seed>65535) return false;
  for(const auto& field : kDisplayParameters) {
    const double v=value.*field.member;
    if(!std::isfinite(v) || v<field.minimum || v>field.maximum) return false;
  }
  return true;
}
bool display_uses_time(const DisplaySettings& value, bool has_fields) noexcept {
  return (value.band_speed!=0 && (value.band_strength>0 || has_fields)) ||
      (value.signal_rate!=0 && (value.flicker>0 || value.row_offset>0 || value.row_dropout>0 || has_fields));
}
DisplayPatch display_preset(DisplayPreset preset) {
  DisplaySettings value;
  switch(preset) {
    case DisplayPreset::scanlines: break;
    case DisplayPreset::lcd:
      value.scan_strength=0; value.cell_strength=.6; value.subpixel_strength=.65; value.pitch=4; break;
    case DisplayPreset::crt:
      value.scan_strength=.4; value.subpixel_strength=.65; value.layout=DisplayLayout::slots;
      value.phosphor=.6; value.emission=.35; value.flicker=.04; break;
    case DisplayPreset::led:
      value.scan_strength=0; value.cell_strength=1; value.gap=.25; value.rounding=1;
      value.sampling=DisplaySampling::cells; value.emission=.5; break;
    case DisplayPreset::monochrome:
      value.tint_amount=1; value.emission=.3; value.phosphor=.4; break;
  }
  DisplayPatch patch;
  for(const auto& field : kDisplayParameters) patch.*field.patch=value.*field.member;
  patch.seed=value.seed; patch.layout=value.layout; patch.space=value.space; patch.sampling=value.sampling;
  return patch;
}
} // namespace vecto::core
