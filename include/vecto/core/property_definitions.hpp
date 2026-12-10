#pragma once
#include <cstdint>
#include <span>
#include <string_view>
#include <string>
#include <vector>

namespace vecto::core {
enum class PropertyType : std::uint8_t { number, boolean, color, visibility, string, alignment };
// One choice of an enum property, in display order: the descriptor's integer
// value, and the value and label the inspector shows for it.
struct PropertyChoice final {
  std::int64_t index{};
  std::string value, label;
};
struct PropertyDefinition final {
  std::string_view id, label;
  PropertyType type;
  // Optional shared presentation metadata; validation remains document-owned.
  std::string choices{}; // Pipe-separated enum labels; text enums use these values.
  double minimum{-1000000}, maximum{1000000}, step{1};
  // Presentation of inspector rows built from the descriptors. Integer
  // descriptors show no decimals. Shared node properties carry no section;
  // each tab places them.
  std::vector<PropertyChoice> options{};
  int decimals{2};
  double display_scale{1};  // shown value = stored value * display_scale
  std::string_view unit{}, section{}, tooltip{};
};
// Shared inspector/graph catalog. Eligibility and sampled values come from the document.
[[nodiscard]] std::span<const PropertyDefinition> property_definitions();
[[nodiscard]] const PropertyDefinition* find_property_definition(std::string_view id);
// The property families of the Generate inspector's object page.
[[nodiscard]] std::span<const std::string_view> generate_inspector_prefixes() noexcept;
[[nodiscard]] bool generate_inspector_property(std::string_view id) noexcept;
struct PrimitiveIntent;
[[nodiscard]] bool primitive_has_property(const PrimitiveIntent&, std::string_view) noexcept;
[[nodiscard]] bool primitive_property_visible(const PrimitiveIntent&, std::string_view) noexcept;
[[nodiscard]] bool primitive_discrete_property(std::string_view property) noexcept;
[[nodiscard]] std::string_view primitive_property_label(const PrimitiveIntent&, std::string_view id, std::string_view fallback) noexcept;
}
