#pragma once
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class ChannelShuffleOperation {
  copy, add, subtract, bit_and, bit_or, bit_xor, multiply, divide,
  maximum, minimum, negative, solid, clear, difference, signed_add
};
enum class ChannelShuffleSource {
  red, green, blue, alpha, hue, saturation_hsl, lightness, saturation_hsv, value,
  luminance, zero, half, one, unchanged
};
template<class T> inline constexpr auto channel_shuffle_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto channel_shuffle_enum_names<ChannelShuffleOperation> =
    std::array<std::string_view, 15>{"copy", "add", "subtract", "and", "or", "xor", "multiply",
        "divide", "maximum", "minimum", "negative", "solid", "clear", "difference", "signed_add"};
template<> inline constexpr auto channel_shuffle_enum_names<ChannelShuffleSource> =
    std::array<std::string_view, 14>{"red", "green", "blue", "alpha", "hue", "saturation_hsl",
        "lightness", "saturation_hsv", "value", "luminance", "zero", "half", "one", "unchanged"};
inline constexpr std::array<std::string_view, 15> channel_shuffle_operation_labels{
    "Copy", "Add", "Subtract", "AND", "OR", "XOR", "Multiply", "Divide", "Maximum", "Minimum",
    "Negative", "Solid", "Clear", "Difference", "Signed Add"};
inline constexpr std::array<std::string_view, 14> channel_shuffle_source_labels{
    "Red", "Green", "Blue", "Alpha", "Hue", "Saturation (HSL)", "Lightness (HSL)",
    "Saturation (HSV)", "Value (HSV)", "Luminance", "Zero (0)", "Half (0.5)", "One (1)", "Unchanged"};
template<class T> constexpr std::string_view channel_shuffle_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < channel_shuffle_enum_names<T>.size() ? channel_shuffle_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_channel_shuffle_enum(std::string_view value) {
  for (std::size_t i = 0; i < channel_shuffle_enum_names<T>.size(); ++i)
    if (channel_shuffle_enum_names<T>[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
// Sources read original straight input: linear RGBA/Rec.709 luminance, or bounded
// encoded-sRGB HSL/HSV components as scalar data. Amount mixes each channel independently. Unchanged skips
// the operation entirely; the default alpha route preserves input coverage.
struct ChannelShuffleSettings final {
#define CHANNEL_SHUFFLE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "channel_shuffle_fields.inc"
#undef CHANNEL_SHUFFLE_FIELD
  friend bool operator==(const ChannelShuffleSettings&, const ChannelShuffleSettings&) = default;
};
struct ChannelShufflePatch final {
#define CHANNEL_SHUFFLE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "channel_shuffle_fields.inc"
#undef CHANNEL_SHUFFLE_FIELD
  friend bool operator==(const ChannelShufflePatch&, const ChannelShufflePatch&) = default;
};
inline void apply_channel_shuffle_patch(ChannelShuffleSettings& value, const ChannelShufflePatch& patch) {
#define CHANNEL_SHUFFLE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "channel_shuffle_fields.inc"
#undef CHANNEL_SHUFFLE_FIELD
}
template<class T> bool valid_channel_shuffle_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !channel_shuffle_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_channel_shuffle(const ChannelShuffleSettings& value) {
#define CHANNEL_SHUFFLE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_channel_shuffle_field(value.MEMBER, LOW, HIGH)) return false;
#include "channel_shuffle_fields.inc"
#undef CHANNEL_SHUFFLE_FIELD
  return true;
}
} // namespace vecto::core
