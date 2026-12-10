#include "vecto/core/delta_keyer.hpp"
#include <cmath>

namespace vecto::core {
namespace {
#define NUMBER(MEMBER,LABEL,SECTION,LOW,HIGH,SCALE,TIP) \
  DeltaKeyerNumber{"delta_keyer." #MEMBER,LABEL,SECTION,TIP,&DeltaKeyerSettings::MEMBER,&DeltaKeyerPatch::MEMBER,LOW,HIGH,SCALE}
constexpr auto numbers=std::array{
  NUMBER(gain,"Gain","Key",0,10,100,"Strength of screen subtraction. 100% is the measured color-difference key."),
  NUMBER(balance,"Balance","Key",0,1,100,"Mix the minimum and maximum non-screen channels used to separate neutral foreground from screen."),
  NUMBER(pre_blur,"Pre-blur","Key",0,100,1,"Denoise the key input only; foreground RGB stays sharp. Radius in owner-local units."),
  NUMBER(clean_plate_mix,"Clean Plate Mix","Key",0,1,100,"Mix the sampled screen color with the aligned clean plate. Transparent plate pixels use the sampled color."),
  NUMBER(pre_threshold,"Color Range","Pre Matte",0,2,100,"Remove screen-like chromaticities before fine keying. Range is measured in normalized linear RGB."),
  NUMBER(pre_softness,"Soft Range","Pre Matte",0,1,100,"Feather the pre-matte color selection."),
  NUMBER(pre_erode,"Erode / Dilate","Pre Matte",-100,100,1,"Negative shrinks the pre-matte foreground; positive expands it. Owner-local units."),
  NUMBER(pre_blur_radius,"Blur","Pre Matte",0,100,1,"Soften the pre-matte in owner-local units."),
  NUMBER(black_clip,"Black Clip","Matte",0,1,100,"Force values below this threshold transparent."),
  NUMBER(white_clip,"White Clip","Matte",0,1,100,"Force values above this threshold opaque."),
  NUMBER(matte_gamma,"Gamma","Matte",.01,10,1,"Reshape partial coverage without changing matte endpoints."),
  NUMBER(erode_dilate,"Erode / Dilate","Matte",-100,100,1,"Negative shrinks foreground; positive expands it. Owner-local units."),
  NUMBER(matte_blur,"Blur","Matte",0,100,1,"Soften matte edges in owner-local units."),
  NUMBER(clean_foreground,"Clean Foreground","Matte",0,1,100,"Close small transparent holes while retaining distant background."),
  NUMBER(clean_background,"Clean Background","Matte",0,1,100,"Remove small opaque speckles while retaining connected foreground."),
  NUMBER(restore_fringe,"Restore Fringe","Matte",0,1,100,"Recover the original fine key in the edge band after matte cleanup."),
  NUMBER(spill_strength,"Spill Amount","Fringe",0,2,100,"Suppress excess screen-channel color independently of the key."),
  NUMBER(spill_balance,"Spill Balance","Fringe",0,1,100,"Mix the minimum and maximum non-screen channels for spill suppression."),
  NUMBER(spill_luma,"Luminance Recovery","Fringe",0,1,100,"Restore luminance lost to spill suppression using the neutral spill reference."),
  NUMBER(fringe_size,"Fringe Size","Fringe",0,100,1,"Width of the edge band for recovery and replacement. Owner-local units."),
  NUMBER(fringe_gamma,"Fringe Gamma","Fringe",.01,10,1,"Shape the fringe correction falloff."),
  NUMBER(edge_mix,"Edge Recovery","Fringe",0,1,100,"Unmix screen contamination at partial-coverage edges using the sampled color or clean plate."),
  NUMBER(key_shadows,"Shadow Key","Tuning",0,2,100,"Key gain in shadows."),
  NUMBER(key_midtones,"Midtone Key","Tuning",0,2,100,"Key gain in midtones."),
  NUMBER(key_highlights,"Highlight Key","Tuning",0,2,100,"Key gain in highlights."),
  NUMBER(spill_shadows,"Shadow Spill","Tuning",0,2,100,"Spill correction in shadows when Separate Spill Tuning is enabled."),
  NUMBER(spill_midtones,"Midtone Spill","Tuning",0,2,100,"Spill correction in midtones when Separate Spill Tuning is enabled."),
  NUMBER(spill_highlights,"Highlight Spill","Tuning",0,2,100,"Spill correction in highlights when Separate Spill Tuning is enabled."),
  NUMBER(range_low,"Shadow Boundary","Tuning",0,1,100,"Shadow-to-midtone boundary in linear luminance."),
  NUMBER(range_high,"Highlight Boundary","Tuning",0,1,100,"Midtone-to-highlight boundary in linear luminance."),
  NUMBER(range_softness,"Range Softness","Tuning",.001,1,100,"Smooth overlap of tonal correction ranges.")
};
#undef NUMBER
}
std::span<const DeltaKeyerNumber> delta_keyer_numbers() noexcept {return numbers;}
void apply_delta_keyer_patch(DeltaKeyerSettings& value,const DeltaKeyerPatch& patch) {
  for (const auto& field:numbers) if (const auto& edit=patch.*field.patch) value.*field.member=*edit;
#define COPY(MEMBER) if (patch.MEMBER) value.MEMBER=*patch.MEMBER
  COPY(screen); COPY(view); COPY(spill); COPY(source_alpha); COPY(replace);
  COPY(screen_color); COPY(key_reference); COPY(spill_reference); COPY(edge_color);
  COPY(pre_matte); COPY(lock_balance); COPY(lock_tuning); COPY(invert_solid); COPY(invert_garbage);
  COPY(solid_luminance); COPY(garbage_luminance);
#undef COPY
}
bool valid_delta_keyer(const DeltaKeyerSettings& value) noexcept {
  for (const auto& field:numbers) {
    const auto number=value.*field.member;
    if (!std::isfinite(number) || number<field.minimum || number>field.maximum) return false;
  }
  return !keyer_enum_name(value.screen).empty() && !keyer_enum_name(value.view).empty() &&
      !keyer_enum_name(value.spill).empty() && !keyer_enum_name(value.source_alpha).empty() &&
      !keyer_enum_name(value.replace).empty() && valid_color(value.screen_color) &&
      valid_color(value.key_reference) && valid_color(value.spill_reference) && valid_color(value.edge_color);
}
} // namespace vecto::core
