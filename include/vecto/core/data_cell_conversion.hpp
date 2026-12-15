#pragma once
// Converting a Data Source cell to a field's value (docs/features/data-sources.md 6, 6.1, 6.3).
// One conversion table is used by fixed links (the Data Table node) and Data Source Fields.
// Locale-free: the source's stored decimal is the only number setting.
#include "vecto/core/color.hpp"
#include "vecto/core/data_format.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace vecto::core {

class DataTable;

// "1.234,5" (decimal comma), "1,234.5" (decimal point), "12%" = 0.12, "1e3", "-4", "+2".
// Thousands grouping uses the other mark (or a space/apostrophe) in groups of three digits.
[[nodiscard]] std::optional<double> parse_data_number(std::string_view cell, DataDecimal) noexcept;
// true/false, yes/no, on/off, case-insensitive; otherwise a number (non-zero = true).
[[nodiscard]] std::optional<bool> parse_data_switch(std::string_view cell, DataDecimal) noexcept;
// #RGB, #RRGGBB, #RRGGBBAA, rgb()/rgba() and CSS color names, read as sRGB.
[[nodiscard]] std::optional<Color> parse_data_color(std::string_view cell) noexcept;

// One choice of an enum target: its shown and saved name.
struct DataChoice final {
  std::string_view shown, saved;
};
// The choice's position: its shown or saved name (case-insensitive), or a 0-based position.
[[nodiscard]] std::optional<std::size_t> parse_data_choice(std::string_view cell, std::span<const DataChoice> choices,
                                                           DataDecimal) noexcept;

// One read of a column at a (possibly fractional) row position (6.3). Numbers and colors
// blend the two neighboring rows when `interpolate` is set; text, switches and choices use
// the lower row. A missing row or column reads invalid with an empty text.
struct DataCellRead final {
  bool exists{};                 // The row and column exist.
  std::string text;              // The lower row's cell.
  std::optional<double> number;  // Converted (and blended) number.
  std::optional<bool> boolean;
  std::optional<Color> color;
};
[[nodiscard]] DataCellRead read_data_cell(const DataTable&, std::size_t column, double row, bool interpolate,
                                          DataDecimal, bool factorize = false);
// Reads the value at `path` of a JSON source's document (4.5), whatever its Records are. `exists`
// is false for other formats and for a path that leads nowhere.
[[nodiscard]] DataCellRead read_data_path(const DataTable&, std::string_view path);

}  // namespace vecto::core
