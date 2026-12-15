// Data Source Field reads (docs/features/data-sources.md 6, 9.2, 9.3).
#include "vecto/core/data_source_field.hpp"

#include "vecto/core/data_cell_conversion.hpp"
#include "vecto/core/data_table.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

Color mix(const Color& a, const Color& b, double t) noexcept {
  return Color{a.red + (b.red - a.red) * t, a.green + (b.green - a.green) * t, a.blue + (b.blue - a.blue) * t,
               a.alpha + (b.alpha - a.alpha) * t};
}

}  // namespace

bool valid_data_source_field(const DataSourceFieldSettings& value) noexcept {
  if (!value.source.text().empty() && !is_uuid_v7(value.source.text())) return false;
  if (value.column.position < -1) return false;
#define VECTO_DATA_SOURCE_VALID_NUMBER(S, M, LABEL, LOW, HIGH) \
  if (!std::isfinite(value.M) || value.M < (LOW) || value.M > (HIGH)) return false;
#define VECTO_DATA_SOURCE_VALID_INTEGER(S, M, LABEL, LOW, HIGH) \
  if (value.M < (LOW) || value.M > (HIGH)) return false;
#define VECTO_DATA_SOURCE_VALID_CHOICE(S, M, LABEL, TYPE) \
  if (data_source_field_name(value.M).empty()) return false;
#define VECTO_DATA_SOURCE_VALID_BOOL(S, M, LABEL)
  VECTO_DATA_SOURCE_FIELD_PROPERTIES(VECTO_DATA_SOURCE_VALID_NUMBER, VECTO_DATA_SOURCE_VALID_INTEGER,
                                     VECTO_DATA_SOURCE_VALID_CHOICE, VECTO_DATA_SOURCE_VALID_BOOL)
#undef VECTO_DATA_SOURCE_VALID_NUMBER
#undef VECTO_DATA_SOURCE_VALID_INTEGER
#undef VECTO_DATA_SOURCE_VALID_CHOICE
#undef VECTO_DATA_SOURCE_VALID_BOOL
  return true;
}

std::optional<double> data_source_field_row(const DataSourceFieldSettings& settings, std::size_t rows,
                                            std::uint32_t ordinal) noexcept {
  if (rows == 0) return std::nullopt;
  if (!settings.fixed_row && settings.row_count > 0 && ordinal >= static_cast<std::uint32_t>(settings.row_count))
    return std::nullopt;
  const double step = settings.fixed_row ? 0.0 : static_cast<double>(ordinal) * std::max(1, settings.every_nth);
  double row = settings.row_index + settings.row_offset + step;
  if (!std::isfinite(row)) return std::nullopt;
  const auto count = static_cast<double>(rows);
  if (settings.wrap_rows) {
    row = std::fmod(row, count);
    if (row < 0) row += count;
    // fmod can round a tiny negative remainder up to the count itself.
    if (row >= count) row = 0;
    return row;
  }
  if (row < 0 || row >= count) return std::nullopt;
  return row;
}

DataSourceFieldRead read_data_source_field(const DataSourceFieldSettings& settings, const DataTable& table,
                                           std::size_t column, DataDecimal decimal, std::uint32_t ordinal) {
  DataSourceFieldRead result;
  const auto row = data_source_field_row(settings, table.row_count(), ordinal);
  if (!row) return result;
  const auto lower = std::floor(*row);
  const double t = *row - lower;
  const bool across_end = settings.wrap_rows && settings.interpolate && t > 0 &&
      static_cast<std::size_t>(lower) + 1 >= table.row_count();
  auto read = read_data_cell(table, column, *row, settings.interpolate && !across_end, decimal, settings.factorize);
  if (!read.exists) return result;
  if (across_end) {
    // Wrapped rows blend the last row into the first, as the rows repeat.
    const auto first = read_data_cell(table, column, 0.0, false, decimal, settings.factorize);
    if (read.number && first.number) read.number = *read.number + (*first.number - *read.number) * t;
    if (read.color && first.color) read.color = mix(*read.color, *first.color, t);
  }
  result.number = read.number;
  result.color = read.color;
  result.text = std::move(read.text);
  return result;
}

double data_source_remap_position(const DataSourceFieldSettings& settings, double number) noexcept {
  const double extent = settings.input_high - settings.input_low;
  double position = std::abs(extent) > 1e-12 ? (number - settings.input_low) / extent
                                             : (number >= settings.input_high ? 1.0 : 0.0);
  if (settings.clamp) position = std::clamp(position, 0.0, 1.0);
  return position;
}

double data_source_remap_output(const DataSourceFieldSettings& settings, double position) noexcept {
  return settings.output_low + (settings.output_high - settings.output_low) * position;
}

}  // namespace vecto::core
