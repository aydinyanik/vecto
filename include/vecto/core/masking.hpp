#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class MaskOperation { intersect, unite, subtract, difference };
// Cryptomatte (Mask objects only): the coverage of the Mask's picked names in a Cryptomatte
// layer image (MaskObjectIntent::mattes); elsewhere it reads as Alpha.
// Red, Green and Blue read one color channel (premultiplied, so outside the source is 0).
enum class MaskInterpretation { alpha, luminance, cryptomatte, red, green, blue };
enum class MaskStage { pre_fx, final_output };
enum class MaskPlacement { output, input, contribution, occluder };
enum class MaskTarget { none = 0, object = 1, effect = 2, group = 4, fill = 8, stroke = 16 };
// How the canvas shows a selected Mask object's coverage in Mask mode (editor session
// state): a transparent red ramp over the result, opaque greyscale, or an opaque
// weight-paint spectrum from blue (0%) to red (100%). ID Colors (Cryptomatte Masks) shows
// the layer's objects in their ID colors, matted ones at full strength; other Masks show a
// Heat Map there.
enum class MaskDisplay : std::uint8_t { none, heat_map, greyscale, spectrum, id_colors };
constexpr MaskTarget operator|(MaskTarget a, MaskTarget b) {
  return static_cast<MaskTarget>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}
constexpr bool mask_targets(MaskTarget targets, MaskTarget category) {
  return (static_cast<unsigned>(targets) & static_cast<unsigned>(category)) != 0;
}
constexpr MaskTarget with_mask_target(MaskTarget targets, MaskTarget category, bool enabled) {
  const auto bits = static_cast<unsigned>(targets), bit = static_cast<unsigned>(category);
  return static_cast<MaskTarget>(enabled ? bits | bit : bits & ~bit);
}
template<class T> inline constexpr auto mask_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto mask_enum_names<MaskOperation> =
    std::array<std::string_view, 4>{"intersect", "union", "subtract", "difference"};
template<> inline constexpr auto mask_enum_names<MaskInterpretation> =
    std::array<std::string_view, 6>{"alpha", "luminance", "cryptomatte", "red", "green", "blue"};
template<> inline constexpr auto mask_enum_names<MaskStage> =
    std::array<std::string_view, 2>{"pre_fx", "final_output"};
template<> inline constexpr auto mask_enum_names<MaskPlacement> =
    std::array<std::string_view, 4>{"output", "input", "contribution", "occluder"};
template<> inline constexpr auto mask_enum_names<MaskTarget> =
    std::array<std::string_view, 32>{
      "none", "object", "effect", "object+effect", "group", "object+group", "effect+group", "object+effect+group",
      "fill", "object+fill", "effect+fill", "object+effect+fill", "group+fill", "object+group+fill", "effect+group+fill", "object+effect+group+fill",
      "stroke", "object+stroke", "effect+stroke", "object+effect+stroke", "group+stroke", "object+group+stroke", "effect+group+stroke", "object+effect+group+stroke",
      "fill+stroke", "object+fill+stroke", "effect+fill+stroke", "object+effect+fill+stroke", "group+fill+stroke", "object+group+fill+stroke", "effect+group+fill+stroke", "object+effect+group+fill+stroke"};
template<class T> constexpr std::string_view mask_enum_name(T value) {
  const auto i = static_cast<std::size_t>(value);
  return i < mask_enum_names<T>.size() ? mask_enum_names<T>[i] : "";
}
template<class T> constexpr std::optional<T> parse_mask_enum(std::string_view value) {
  for (std::size_t i = 0; i < mask_enum_names<T>.size(); ++i)
    if (mask_enum_names<T>[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
// Scene-aligned coverage. Feather is in the consuming owner's local units.
// Target identity and container membership are structural, not sampled channels.
struct MaskSettings final {
#define MASK_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "mask_fields.inc"
#undef MASK_FIELD
  friend bool operator==(const MaskSettings&, const MaskSettings&) = default;
};
struct MaskPatch final {
#define MASK_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER{};
#include "mask_fields.inc"
#undef MASK_FIELD
  friend bool operator==(const MaskPatch&, const MaskPatch&) = default;
};
inline void apply_mask_patch(MaskSettings& value, const MaskPatch& patch) {
#define MASK_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "mask_fields.inc"
#undef MASK_FIELD
}
template<class T> bool valid_mask_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !mask_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_mask(const MaskSettings& value) {
#define MASK_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_mask_field(value.MEMBER, LOW, HIGH)) return false;
#include "mask_fields.inc"
#undef MASK_FIELD
  return true;
}
// A missing accumulator means first enabled mask; its operation is immaterial.
// Strength blends the operation's result with the incoming coverage. Zero is a
// true no-op, including the first mask. Empty stacks retain unrestricted coverage.
inline double combine_mask_coverage(std::optional<double> previous, double mask,
                                    double strength, MaskOperation operation) {
  const double a = previous.value_or(1.0), b = std::clamp(mask, 0.0, 1.0);
  double combined = b;
  if (previous) switch (operation) {
    case MaskOperation::intersect: combined = a * b; break;
    case MaskOperation::unite: combined = a + b - a * b; break;
    case MaskOperation::subtract: combined = a * (1.0 - b); break;
    case MaskOperation::difference: combined = a + b - 2.0 * a * b; break;
  }
  return std::lerp(a, combined, std::clamp(strength, 0.0, 1.0));
}
} // namespace vecto::core
