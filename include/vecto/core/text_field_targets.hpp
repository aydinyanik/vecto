#pragma once
// Field targets of a Text object (docs/features/data-sources.md 9.5, 9.6). A Text object's
// Fields list drives its Text Content, size, tracking and its first fill and stroke colors.
// Text Content combines numeric and text values: a numeric result prints with the list's
// Decimals and Decimal sign settings.
#include "vecto/core/data_format.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {

class Document;
struct FieldAssignment;

// Decimals of a numeric Text Content result: Auto prints the shortest form (30 stays "30").
enum class TextFieldDecimals : std::uint8_t { automatic, d0, d1, d2, d3, d4, d5, d6 };
inline constexpr std::array<std::string_view, 8> kTextFieldDecimalsNames{"auto", "0", "1", "2", "3", "4", "5", "6"};
inline constexpr std::array<std::string_view, 8> kTextFieldDecimalsLabels{"Auto", "0", "1", "2", "3", "4", "5", "6"};
[[nodiscard]] std::string_view text_field_decimals_name(TextFieldDecimals) noexcept;
[[nodiscard]] std::optional<TextFieldDecimals> parse_text_field_decimals(std::string_view) noexcept;
// Decimal sign: "point" or "comma" (data_decimal_name).
[[nodiscard]] std::string_view text_field_decimal_sign_name(DataDecimal) noexcept;
[[nodiscard]] std::optional<DataDecimal> parse_text_field_decimal_sign(std::string_view) noexcept;

// Authored settings of the Text Fields list; both step when keyed.
inline constexpr std::string_view kTextFieldDecimals = "text.field_decimals";
inline constexpr std::string_view kTextFieldDecimalSign = "text.field_decimal_sign";

enum class TextFieldTargetType : std::uint8_t { text, number, color };
struct TextFieldTarget final {
  std::string_view property;
  std::string_view label;
  TextFieldTargetType type{TextFieldTargetType::number};
};
inline constexpr std::string_view kTextFieldContent = "text.content";
inline constexpr std::string_view kTextFieldSize = "text.size";
inline constexpr std::string_view kTextFieldTracking = "text.tracking";
inline constexpr std::string_view kTextFieldFillColor = "text.fill_color";
inline constexpr std::string_view kTextFieldStrokeColor = "text.stroke_color";
inline constexpr std::array<TextFieldTarget, 5> kTextFieldTargets{{
    {kTextFieldContent, "Text Content", TextFieldTargetType::text},
    {kTextFieldSize, "Size", TextFieldTargetType::number},
    {kTextFieldTracking, "Tracking", TextFieldTargetType::number},
    {kTextFieldFillColor, "Fill Color", TextFieldTargetType::color},
    {kTextFieldStrokeColor, "Stroke Color", TextFieldTargetType::color},
}};

// A numeric Text Content result as text (9.5): Auto prints the shortest round-trip form
// without exponent for ordinary magnitudes; 0-6 fixes the decimals. Comma swaps the sign.
[[nodiscard]] std::string format_text_field_number(double value, TextFieldDecimals, DataDecimal);
// Authored text that parses as a plain number counts as a number (9.5): "30", "-2.5", "1,5"
// with a comma sign. Grouping, percent signs and units keep it text.
[[nodiscard]] std::optional<double> text_field_number(std::string_view text, DataDecimal) noexcept;

// Whether `layer` of a Text Content stack supplies text: a Text-typed Value layer reading a
// Data Source Field whose Output is Text. Other layers are numeric (9.5).
[[nodiscard]] bool text_valued_layer(const Document& document, const FieldAssignment& layer) noexcept;

}  // namespace vecto::core
