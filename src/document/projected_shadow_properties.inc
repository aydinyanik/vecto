// Included in effect_document.cpp's anonymous namespace.
template<class T> bool valid_projected_field(T value, double low, double high) {
  if constexpr (std::is_same_v<T, ProjectedShadowEdge>)
    return !projected_shadow_edge_name(value).empty();
  else if constexpr (std::is_same_v<T, bool>) return true;
  else return std::isfinite(value) && value >= low && value <= high;
}
bool valid_projected_shadow(const EffectEntry& effect) {
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (!valid_projected_field(effect.MEMBER, LOW, HIGH)) return false;
#include "vecto/core/projected_shadow_fields.inc"
#undef PROJECTED_FIELD
  return true;
}
bool has_projected_edit(const EffectProperties& properties) {
  bool present{};
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) present = present || properties.MEMBER.has_value();
#include "vecto/core/projected_shadow_fields.inc"
#undef PROJECTED_FIELD
  return present;
}
bool valid_projected_edit_type(EffectType type,const EffectProperties& properties) {
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if(properties.MEMBER && !projected_property_supported(type,#MEMBER)) return false;
#include "vecto/core/projected_shadow_fields.inc"
#undef PROJECTED_FIELD
  return true;
}
void apply_projected_edit(EffectEntry& effect, const EffectProperties& properties) {
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (properties.MEMBER) effect.MEMBER = *properties.MEMBER;
#include "vecto/core/projected_shadow_fields.inc"
#undef PROJECTED_FIELD
}
