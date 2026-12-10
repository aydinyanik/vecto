#include "vecto/core/ocio_effect.hpp"
#include <cmath>

namespace vecto::core {
bool is_ocio_effect(EffectType type) noexcept {
  return type == EffectType::ocio_color_space || type == EffectType::ocio_file ||
      type == EffectType::ocio_look || type == EffectType::ocio_display || type == EffectType::ocio_cdl;
}
bool valid_ocio_effect(const OcioEffectSettings& s) noexcept {
  for (const auto* text : {&s.config, &s.source, &s.destination, &s.file, &s.look,
                           &s.display, &s.view, &s.named_transform})
    if (text->size() > 16384 || text->find('\0') != std::string::npos) return false;
  for (const double v : {s.slope_red, s.slope_green, s.slope_blue, s.saturation})
    if (!std::isfinite(v) || v < 0 || v > 100) return false;
  for (const double v : {s.offset_red, s.offset_green, s.offset_blue})
    if (!std::isfinite(v) || v < -100 || v > 100) return false;
  for (const double v : {s.power_red, s.power_green, s.power_blue})
    if (!std::isfinite(v) || v < .001 || v > 100) return false;
  return true;
}
void apply_ocio_effect_patch(OcioEffectSettings& s, const OcioEffectPatch& p) {
#define COPY(member) if (p.member) s.member = *p.member;
  COPY(config) COPY(source) COPY(destination) COPY(file) COPY(look) COPY(display) COPY(view) COPY(named_transform)
  COPY(inverse) COPY(tetrahedral) COPY(cdl_no_clamp)
  COPY(slope_red) COPY(slope_green) COPY(slope_blue)
  COPY(offset_red) COPY(offset_green) COPY(offset_blue)
  COPY(power_red) COPY(power_green) COPY(power_blue) COPY(saturation)
#undef COPY
}
} // namespace vecto::core
