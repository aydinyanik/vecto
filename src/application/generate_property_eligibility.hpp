#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/cloner_intent.hpp"

namespace vecto::core {

[[nodiscard]] bool point_generation_property_eligible(const PointGenerationIntent&,std::string_view) noexcept;
[[nodiscard]] bool point_generation_layout_property_visible(const PointGenerationIntent&, std::string_view) noexcept;
[[nodiscard]] bool generate_property_eligible(
    const GenerateModifierIntent& value, std::string_view property) noexcept;

}  // namespace vecto::core
