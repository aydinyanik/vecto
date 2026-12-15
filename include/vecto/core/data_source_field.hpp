#pragma once
// Data Source Field (docs/features/data-sources.md 9): each clone reads one row of a Data
// Source column. Route A (9.1): an Effector's Field list passes each clone's distribution
// ordinal, so the Field returns that row's number or color. Numbers pass through unclamped
// unless Remap is on; a color layer uses the cell's color directly (9.4).
#include "vecto/core/color.hpp"
#include "vecto/core/data_format.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/graph_data_cell.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {

class DataTable;

// What the Field reads from its cell. Text drives a Text object's Text Content in clone
// space (route B, 9.6); on other targets a Text output reads the cell's number.
enum class DataSourceFieldOutput : std::uint8_t { number, color, text };

template <class T> inline constexpr auto data_source_field_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto data_source_field_names<DataSourceFieldOutput> =
    std::array<std::string_view, 3>{"number", "color", "text"};
template <class T> constexpr std::string_view data_source_field_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < data_source_field_names<T>.size() ? data_source_field_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_data_source_field(std::string_view text) noexcept {
  for (std::size_t i = 0; i < data_source_field_names<T>.size(); ++i)
    if (text == data_source_field_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}

// The structural settings: which source and column the Field reads. Set from a menu or the
// bridge, never keyed (9.3). The column stores its title and position (graph_data_cell.hpp).
inline constexpr std::string_view kFieldDataSourceSource = "field.data_source.source";
inline constexpr std::string_view kFieldDataSourceColumn = "field.data_source.column";
// Stored with the column title; not a property of its own.
inline constexpr std::string_view kFieldDataSourceColumnPosition = "field.data_source.column_position";
inline constexpr double kDataSourceFieldRowLimit = 4'000'000.0;

// NUMBER(suffix, member, label, low, high), INTEGER(suffix, member, label, low, high),
// CHOICE(suffix, member, label, type), BOOL(suffix, member, label), under
// "field.data_source.<suffix>". All are keyable: numbers interpolate, the rest step.
#define VECTO_DATA_SOURCE_FIELD_PROPERTIES(NUMBER, INTEGER, CHOICE, BOOL) \
  CHOICE("output", output, "Output", DataSourceFieldOutput) \
  BOOL("factorize", factorize, "Factorize") \
  BOOL("fixed_row", fixed_row, "Fixed Row") \
  NUMBER("row_index", row_index, "Row Index", 0.0, 4000000.0) \
  NUMBER("row_offset", row_offset, "Row Offset", -4000000.0, 4000000.0) \
  INTEGER("every_nth", every_nth, "Use Every Nth Row", 1, 1000000) \
  INTEGER("row_count", row_count, "Row Count", 0, 4000000) \
  BOOL("interpolate", interpolate, "Interpolate") \
  BOOL("wrap_rows", wrap_rows, "Wrap Rows") \
  BOOL("remap", remap, "Remap") \
  NUMBER("input_low", input_low, "Input Min", -1000000000000.0, 1000000000000.0) \
  NUMBER("input_high", input_high, "Input Max", -1000000000000.0, 1000000000000.0) \
  NUMBER("output_low", output_low, "Output Min", -1000000000000.0, 1000000000000.0) \
  NUMBER("output_high", output_high, "Output Max", -1000000000000.0, 1000000000000.0) \
  BOOL("clamp", clamp, "Clamp")

struct DataSourceFieldSettings final {
  Uuid source;  // A document.data source; empty until picked.
  GraphDataColumn column;
  DataSourceFieldOutput output{DataSourceFieldOutput::number};
  bool factorize{};  // Number reads each distinct value's first-seen order (6.1).
  bool fixed_row{};  // On: every clone reads Row Index. Off: the clone's ordinal picks the row.
  double row_index{};
  double row_offset{};
  std::int32_t every_nth{1};
  std::int32_t row_count{};  // 0 = all; clones past the count read no value.
  bool interpolate{};
  bool wrap_rows{};
  // Remap (6.2): Input Min/Max map to Output Min/Max through the Field Remap curve.
  bool remap{};
  double input_low{};
  double input_high{1.0};
  double output_low{};
  double output_high{1.0};
  bool clamp{true};
  friend bool operator==(const DataSourceFieldSettings&, const DataSourceFieldSettings&) = default;
};

[[nodiscard]] bool valid_data_source_field(const DataSourceFieldSettings&) noexcept;

// The table row a clone reads: Row Index + Row Offset + ordinal × Use Every Nth Row (9.2),
// wrapped into the table when Wrap Rows is on. nullopt past Row Count or outside the table.
[[nodiscard]] std::optional<double> data_source_field_row(const DataSourceFieldSettings&, std::size_t rows,
                                                          std::uint32_t ordinal) noexcept;

// One clone's read: the cell's number (Factorize applied) and color, blended between rows when
// Interpolate is on and the row is fractional (6.3). Empty when the row or cell is missing.
struct DataSourceFieldRead final {
  std::optional<double> number;
  std::optional<Color> color;
  std::optional<std::string> text;  // The lower row's cell, as written.
};
[[nodiscard]] DataSourceFieldRead read_data_source_field(const DataSourceFieldSettings&, const DataTable&,
                                                         std::size_t column, DataDecimal, std::uint32_t ordinal);

// Remap (6.2) in two steps, so the evaluator can shape the position with the Field Remap
// curve between them: the number's position between Input Min and Max (clamped to 0-1 when
// Clamp is on), then that position scaled to Output Min/Max.
[[nodiscard]] double data_source_remap_position(const DataSourceFieldSettings&, double number) noexcept;
[[nodiscard]] double data_source_remap_output(const DataSourceFieldSettings&, double position) noexcept;

}  // namespace vecto::core
