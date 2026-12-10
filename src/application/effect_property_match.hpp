#pragma once
namespace vecto::core {
struct EffectEntry;
struct EffectProperties;
[[nodiscard]] bool effect_properties_match(const EffectEntry&, const EffectProperties&);
}
