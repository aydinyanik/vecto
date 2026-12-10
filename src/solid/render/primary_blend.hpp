#pragma once
#include "scene.hpp"
#include "vecto/core/blend_mode.hpp"
namespace vecto::solid {
[[nodiscard]] Pixel primary_blend(Pixel source, Pixel destination,
    core::BlendMode, core::BlendModeSpace) noexcept;
}
