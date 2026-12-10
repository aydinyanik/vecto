#pragma once
// Custom properties: typed values a rigger adds to any object (Attributes ›
// Custom Properties › Add Property), for controls, drivers and poses. Each has a
// stable id; its animation address is custom.<type>.<id>.
#include "vecto/core/animation_value.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/preset_input_binding.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct ImageIntent;
// A Path control relinks still images, videos and audio, never scans/sequences or scenes.
[[nodiscard]] bool valid_custom_path_source(const ImageIntent&) noexcept;

enum class CustomPropertyType : std::uint8_t { number, boolean, choice, color, path };
inline constexpr std::array<std::string_view, 5> kCustomPropertyTypeNames{"number", "boolean", "choice", "color", "path"};
[[nodiscard]] constexpr std::string_view custom_property_type_name(CustomPropertyType type) noexcept {
  return kCustomPropertyTypeNames[static_cast<std::size_t>(type)];
}
[[nodiscard]] constexpr std::optional<CustomPropertyType> parse_custom_property_type(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kCustomPropertyTypeNames.size(); ++i)
    if (kCustomPropertyTypeNames[i] == name) return static_cast<CustomPropertyType>(i);
  return std::nullopt;
}

enum class CustomPropertyComparison : std::uint8_t { equal, not_equal, less, less_equal, greater, greater_equal };
struct CustomPropertyCondition final {
  Uuid control;
  CustomPropertyComparison comparison{CustomPropertyComparison::equal};
  AnimationValue value{false};
  friend bool operator==(const CustomPropertyCondition&, const CustomPropertyCondition&) = default;
};

// A collapsible Attributes section that groups custom properties (setup preset interfaces).
struct CustomPropertyGroup final {
  Uuid id;
  std::string title;
  bool collapsed{};  // Collapsed by default.
  bool asset_interface{};  // Asset tab; otherwise Custom.
  std::vector<CustomPropertyCondition> show_when{};
  bool show_any{};
  friend bool operator==(const CustomPropertyGroup&, const CustomPropertyGroup&) = default;
};

struct CustomProperty final {
  Uuid id;
  std::string name;
  CustomPropertyType type{CustomPropertyType::number};
  // The authored value and the reset value: a number (double), Boolean (bool),
  // choice (the option's text, Step) or color.
  AnimationValue value{0.0}, neutral{0.0};
  double minimum{0}, maximum{1};  // number: configured range; Minimum may exceed Maximum
  bool clamp_min{true}, clamp_max{true};  // Enforce each configured bound independently.
  double step{0.01};              // number: field scrub step
  double decimals{2};             // number: shown digits
  std::vector<std::string> options;  // choice, in menu order
  std::optional<Uuid> group;         // A CustomPropertyGroup of the same owner.
  std::string description;           // Tooltip.
  bool asset_interface{};            // Asset tab; otherwise Custom.
  std::optional<Uuid> row;           // Adjacent pair within the same group/tab; absent means a full row.
  // Structural media-source binding, never an animation channel. Files are prepared
  // and retained by the ordinary media relink command before values are committed.
  std::vector<Uuid> media_targets{};
  friend bool operator==(const CustomProperty&, const CustomProperty&) = default;
};

[[nodiscard]] bool custom_property_group_visible(const CustomPropertyGroup&, const std::vector<CustomProperty>&);

// One owner's custom properties, in Attributes order.
struct CustomProperties final {
  Uuid owner;
  std::vector<CustomProperty> properties;
  std::vector<CustomPropertyGroup> groups;
  std::vector<PresetPlacement> presets{};
  friend bool operator==(const CustomProperties&, const CustomProperties&) = default;
};

inline constexpr std::string_view kCustomPropertyPrefix = "custom.";
// The animation address of a property: custom.<type>.<id>.
[[nodiscard]] std::string custom_property_address(const CustomProperty& property);
// The id an address names, when it is a custom property address.
[[nodiscard]] std::optional<Uuid> custom_property_id(std::string_view address) noexcept;
// A new property of `type` with defaults: Number 0 (0..1), Off, the first of two
// options, or white.
[[nodiscard]] CustomProperty make_custom_property(CustomPropertyType type, std::string name);
// Name, type/value agreement, finite ranges, unique non-empty choice options.
[[nodiscard]] bool valid_custom_property(const CustomProperty& property) noexcept;
[[nodiscard]] bool valid_custom_property_layout(const std::vector<CustomProperty>&,
                                                 const std::vector<CustomPropertyGroup>&);
// Effective numeric limits; disabled clamps permit every finite number on that side.
[[nodiscard]] double custom_property_minimum(const CustomProperty&) noexcept;
[[nodiscard]] double custom_property_maximum(const CustomProperty&) noexcept;
// A value of the property's type, clamped to enabled bounds or matched to an option.
[[nodiscard]] std::optional<AnimationValue> custom_property_value(const CustomProperty& property,
                                                                  const AnimationValue& value);

// Borrows its Document. Returned pointers remain valid until the store is mutated.
class CustomPropertyFamily final {
 public:
  explicit CustomPropertyFamily(Document& document) noexcept : document_(document) {}
  CustomPropertyFamily(const CustomPropertyFamily&) = delete;
  CustomPropertyFamily& operator=(const CustomPropertyFamily&) = delete;
  [[nodiscard]] const std::vector<CustomProperties>& all() const noexcept;
  [[nodiscard]] const CustomProperties* of(const Uuid& owner) const noexcept;
  [[nodiscard]] const CustomProperty* find(const Uuid& owner, const Uuid& property) const noexcept;
  [[nodiscard]] CustomProperty* mutable_find(const Uuid& owner, const Uuid& property);
  // Replaces the owner's properties (empty removes the record): validates them,
  // keeps names and ids unique per owner, and removes the animation tracks of
  // removed properties and of properties whose type changed.
  // The owner's groups are kept; properties may only name existing groups.
  [[nodiscard]] bool set(const Uuid& owner, std::vector<CustomProperty> properties);
  // Replaces properties and groups together.
  [[nodiscard]] bool set(const Uuid& owner, std::vector<CustomProperty> properties, std::vector<CustomPropertyGroup> groups);
  // Decoding: adds a new owner's validated properties, whatever its locks, keeping tracks.
  [[nodiscard]] bool restore(const Uuid& owner, std::vector<CustomProperty> properties,
                             std::vector<CustomPropertyGroup> groups = {}, std::vector<PresetPlacement> presets = {});
  [[nodiscard]] bool set_presets(const Uuid& owner, std::vector<PresetPlacement> presets);
  // Resource I/O on a staged document: rewrite inert fallback documents without evaluating them.
  void rewrite_preset_fallbacks(const std::function<void(Document&)>& rewrite);
  // Deletion cleanup: drops the records of erased owners.
  void erase_references(const std::function<bool(const Uuid&)>& erased);

 private:
  Document& document_;
};

}  // namespace vecto::core
