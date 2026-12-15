// Text Field targets and number printing (docs/features/data-sources.md 9.5).
#include "vecto/core/text_field_targets.hpp"

#include "vecto/core/data_source_field.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>

namespace vecto::core {

std::string_view text_field_decimals_name(TextFieldDecimals value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kTextFieldDecimalsNames.size() ? kTextFieldDecimalsNames[index] : std::string_view{};
}

std::optional<TextFieldDecimals> parse_text_field_decimals(std::string_view text) noexcept {
  for (std::size_t i = 0; i < kTextFieldDecimalsNames.size(); ++i)
    if (text == kTextFieldDecimalsNames[i]) return static_cast<TextFieldDecimals>(i);
  return std::nullopt;
}

std::string_view text_field_decimal_sign_name(DataDecimal value) noexcept {
  return value == DataDecimal::comma ? "comma" : "point";
}

std::optional<DataDecimal> parse_text_field_decimal_sign(std::string_view text) noexcept {
  if (text == "point") return DataDecimal::point;
  if (text == "comma") return DataDecimal::comma;
  return std::nullopt;
}

std::string format_text_field_number(double value, TextFieldDecimals decimals, DataDecimal sign) {
  if (!std::isfinite(value)) return {};
  if (value == 0.0) value = 0.0;  // No "-0".
  char buffer[128];
  std::to_chars_result written{};
  if (decimals == TextFieldDecimals::automatic) {
    // The shortest form that reads back the same value; fixed notation for ordinary sizes.
    const bool fixed = std::abs(value) < 1e15 && (value == 0.0 || std::abs(value) >= 1e-6);
    written = fixed ? std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed)
                    : std::to_chars(buffer, buffer + sizeof buffer, value);
  } else {
    const int places = static_cast<int>(decimals) - 1;
    written = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, places);
  }
  if (written.ec != std::errc{}) return {};
  std::string result(buffer, written.ptr);
  // A tiny negative value rounded to zero prints without its sign.
  if (result.starts_with('-') && result.find_first_not_of("-0.") == std::string::npos) result.erase(0, 1);
  if (sign == DataDecimal::comma)
    for (auto& c : result)
      if (c == '.') c = ',';
  return result;
}

std::optional<double> text_field_number(std::string_view text, DataDecimal sign) noexcept {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  if (text.empty() || text.size() > 64) return std::nullopt;
  char buffer[64];
  std::size_t size{};
  std::size_t start{};
  if (text.front() == '+') start = 1;
  for (std::size_t i = start; i < text.size(); ++i) {
    char c = text[i];
    if (c == ',' && sign == DataDecimal::comma) c = '.';
    else if (c == '.' && sign == DataDecimal::comma) return std::nullopt;
    else if (c == ',') return std::nullopt;
    buffer[size++] = c;
  }
  double value{};
  const auto parsed = std::from_chars(buffer, buffer + size, value, std::chars_format::fixed);
  if (parsed.ec != std::errc{} || parsed.ptr != buffer + size || !std::isfinite(value)) return std::nullopt;
  return value;
}

bool text_valued_layer(const Document& document, const FieldAssignment& layer) noexcept {
  if (layer.kind != FieldLayerKind::source || layer.mode != FieldLayerMode::value ||
      layer.value_type != FieldValueType::text)
    return false;
  const auto* field = document.find_field(layer.field_id);
  return field && field->kind == FieldKind::data_source && field->data_source.output == DataSourceFieldOutput::text;
}

}  // namespace vecto::core
