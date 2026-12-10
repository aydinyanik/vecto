#pragma once
#include "vecto/core/effect_types.hpp"

namespace vecto::core {
struct EffectEntry;

// A new FX of `type` with a fresh id and the settings creation gives it (radiance radii and
// glow color modes, Light Rays' projection, Repeat passes and so on). Reset values of an FX
// setting come from here so they match a newly added FX.
[[nodiscard]] EffectEntry default_effect(EffectType type);
}  // namespace vecto::core
