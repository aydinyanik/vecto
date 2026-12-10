// Included inside the effect document's anonymous namespace.
bool valid_motion_blur(const EffectEntry& e) {
  return !motion_blur_mode_name(e.motion_blur_mode).empty() &&
      !motion_blur_rendering_name(e.motion_blur_rendering).empty() &&
      is_finite(e.motion_blur_shutter) && e.motion_blur_shutter >= 0 &&
      e.motion_blur_shutter <= 360 && e.motion_blur_samples >= 1 &&
      e.motion_blur_samples <= 128 && is_finite(e.motion_blur_alignment) &&
      e.motion_blur_alignment >= -1 && e.motion_blur_alignment <= 1;
}
bool has_motion_blur_edit(const EffectProperties& p) {
  bool present{};
#define MOTION_BLUR_FIELD(M) present = present || p.M.has_value();
#include "vecto/core/motion_blur_fields.inc"
#undef MOTION_BLUR_FIELD
  return present;
}
