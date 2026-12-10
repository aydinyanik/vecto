#pragma once
#include "vecto/core/solid_intent.hpp"
#include <array>

namespace vecto::solid {
struct MaterialPreset { const char* name; core::SolidMaterialIntent material; };
inline const std::array<MaterialPreset,5> kMaterialPresets{{
    {"Plastic",{.base_color={.18,.45,.8,1.0,core::ColorSpace::linear_srgb},.roughness=.35,.coat=.25}},
    {"Metal",{.base_color={.9,.68,.35,1.0,core::ColorSpace::linear_srgb},.roughness=.22,.metalness=1}},
    {"Ceramic",{.base_color={.85,.85,.82,1.0,core::ColorSpace::linear_srgb},.roughness=.22,.coat=1}},
    {"Glass",{.base_color={1.0,1.0,1.0,1.0,core::ColorSpace::linear_srgb},.roughness=.06,.transmission=1,.ior=1.5}},
    {"Wax",{.base_color={.9,.55,.25,1.0,core::ColorSpace::linear_srgb},.roughness=.3,.subsurface_weight=1,
        .subsurface_radius=25}}
}};
}
