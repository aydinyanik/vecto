#pragma once
// Parse options of a Data Source (docs/features/data-sources.md 3.1, 4.4). Shared by the
// document record (data_source.hpp) and the parser (data_table.hpp). Saved by name.
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class DataFormat : std::uint8_t { csv, tsv, json, unknown };
enum class DataDelimiter : std::uint8_t { comma, semicolon, tab, pipe };
enum class DataEncoding : std::uint8_t { utf8, utf16le, utf16be, windows1252 };
enum class DataDecimal : std::uint8_t { point, comma };

[[nodiscard]] std::string_view data_format_name(DataFormat) noexcept;
[[nodiscard]] std::string_view data_delimiter_name(DataDelimiter) noexcept;
[[nodiscard]] std::string_view data_encoding_name(DataEncoding) noexcept;
[[nodiscard]] std::string_view data_decimal_name(DataDecimal) noexcept;
[[nodiscard]] std::optional<DataFormat> data_format_from_name(std::string_view) noexcept;
[[nodiscard]] std::optional<DataDelimiter> data_delimiter_from_name(std::string_view) noexcept;
[[nodiscard]] std::optional<DataEncoding> data_encoding_from_name(std::string_view) noexcept;
[[nodiscard]] std::optional<DataDecimal> data_decimal_from_name(std::string_view) noexcept;
[[nodiscard]] char data_delimiter_char(DataDelimiter) noexcept;
// The format a file name implies: ".csv" csv, ".tsv"/".tab" tsv, ".json" json, else csv
// (a sniffable text table is the common case; the parser then detects the delimiter).
[[nodiscard]] DataFormat data_format_from_path(std::string_view path) noexcept;

}  // namespace vecto::core
