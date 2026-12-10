// Included in effect_document.cpp's anonymous namespace.
bool valid_light_effect(const EffectEntry& effect) {
  if(effect.type!=EffectType::light_rays && effect.light_color_mode==LightColorMode::ramp) return false;
  const auto valid=[](const auto& value,double low,double high) {
    using T=std::remove_cvref_t<decltype(value)>;
    if constexpr (std::is_enum_v<T>) return !effect_animation_enum_name(value).empty();
    else if constexpr (std::is_same_v<T,Color>) return valid_color(value);
    else return std::isfinite(double(value)) && double(value)>=low && double(value)<=high;
  };
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) if (!valid(effect.MEMBER, LOW, HIGH)) return false;
#include "vecto/core/light_effect_fields.inc"
#undef LIGHT_FIELD
  return true;
}
