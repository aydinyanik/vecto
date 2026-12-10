#pragma once

#include <cstdint>
#include <string_view>

namespace vecto::core {

enum class GenerateModifierKind : std::uint8_t;

struct GrowthIntent final {
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) double M{D};
#define VECTO_GROWTH_BOOL(M, L, S, D, K) bool M{D};
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
  friend bool operator==(const GrowthIntent&, const GrowthIntent&) = default;
};

[[nodiscard]] unsigned growth_kind_mask(GenerateModifierKind kind) noexcept;
[[nodiscard]] bool is_growth_kind(GenerateModifierKind kind) noexcept;
[[nodiscard]] bool valid_growth_intent(const GrowthIntent& value) noexcept;
[[nodiscard]] bool growth_property_eligible(GenerateModifierKind kind, std::string_view property) noexcept;
[[nodiscard]] std::string_view growth_property_section(std::string_view property) noexcept;

} // namespace vecto::core
