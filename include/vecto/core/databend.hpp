#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class DatabendMode { buffer_slip, bit_damage };
enum class DatabendBitOperation { flip, clear };
template<class T> inline constexpr std::array<std::string_view, 0> databend_enum_names{};
template<> inline constexpr std::array<std::string_view, 2> databend_enum_names<DatabendMode>{"buffer_slip", "bit_damage"};
template<> inline constexpr std::array<std::string_view, 2> databend_enum_names<DatabendBitOperation>{"flip", "clear"};
template<class T> constexpr std::string_view databend_enum_name(T value) {
  const auto i = static_cast<std::size_t>(value);
  return i < databend_enum_names<T>.size() ? databend_enum_names<T>[i] : "";
}
template<class T> constexpr std::optional<T> parse_databend_enum(std::string_view name) {
  for (std::size_t i = 0; i < databend_enum_names<T>.size(); ++i)
    if (databend_enum_names<T>[i] == name) return static_cast<T>(i);
  return std::nullopt;
}
// The stream is virtual interleaved RGB bytes, anchored in the incoming owner's
// local bounds. Cell size is in document units, never viewport/device pixels.
struct DatabendSettings final {
#define DATABEND_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "databend_fields.inc"
#undef DATABEND_FIELD
  friend bool operator==(const DatabendSettings&, const DatabendSettings&) = default;
};
struct DatabendPatch final {
#define DATABEND_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "databend_fields.inc"
#undef DATABEND_FIELD
  friend bool operator==(const DatabendPatch&, const DatabendPatch&) = default;
};
inline void apply_databend_patch(DatabendSettings& value, const DatabendPatch& patch) {
#define DATABEND_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "databend_fields.inc"
#undef DATABEND_FIELD
}
template<class T> bool valid_databend_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !databend_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_databend(const DatabendSettings& value) {
#define DATABEND_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_databend_field(value.MEMBER, LOW, HIGH)) return false;
#include "databend_fields.inc"
#undef DATABEND_FIELD
  return true;
}
} // namespace vecto::core
