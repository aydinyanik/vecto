#pragma once
#include "vecto/core/document_algorithms.hpp"
namespace vecto::core {
[[nodiscard]] bool is_light_effect(EffectType) noexcept;
[[nodiscard]] bool is_color_effect(EffectType) noexcept;
} // namespace vecto::core
