#pragma once
// A parsed Data Source table (docs/features/data-sources.md 2, 3.2, 4.4, 10.2): column titles
// and rows of UTF-8 cells. Session runtime state, shared and immutable once built; never
// stored in Document. Framework-free.
#include "vecto/core/data_format.hpp"
#include "vecto/core/data_json.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vecto::core {

inline constexpr std::size_t kDataSourceMaxBytes = 64ULL * 1024 * 1024;
inline constexpr std::size_t kDataSourceMaxEmbeddedBytes = 16ULL * 1024 * 1024;
inline constexpr std::size_t kDataTableMaxCells = 4'000'000;
inline constexpr std::size_t kDataCellMaxBytes = 65'536;
inline constexpr std::size_t kDataDetectRecords = 20;

// The first row of key matches: `row` is the first data row whose key cell equals the key,
// `duplicate` is set when a later row has the same key (first match wins; the caller warns).
struct DataKeyMatch final {
  std::optional<std::size_t> row;
  bool duplicate{};
};

class DataTable final {
 public:
  // `records` holds every parsed record, the header row included when `header` is set.
  // Titles are derived here (4.4): trimmed, empty -> "Column C", duplicates -> "Name (2)";
  // without a header they are the column letters A, B, … AA.
  // `json` is the document the records came from; `keyed` marks titles that are its keys (4.5).
  DataTable(std::vector<std::vector<std::string>> records, bool header,
            std::shared_ptr<const DataJson> json = nullptr, bool keyed = false);
  DataTable(const DataTable&) = delete;
  DataTable& operator=(const DataTable&) = delete;

  [[nodiscard]] bool header() const noexcept { return header_; }
  // The whole JSON document (Row by Path); null for CSV and TSV.
  [[nodiscard]] const DataJson* json() const noexcept { return json_.get(); }
  // The titles are JSON keys: "First row is header" does not apply.
  [[nodiscard]] bool keyed() const noexcept { return keyed_; }
  [[nodiscard]] std::size_t column_count() const noexcept { return titles_.size(); }
  [[nodiscard]] std::size_t row_count() const noexcept { return rows_; }
  [[nodiscard]] std::span<const std::string> titles() const noexcept { return titles_; }
  // The first record as written (a header row's raw titles, or data row 0 without a header).
  [[nodiscard]] std::span<const std::string> first_record() const noexcept { return first_record_; }
  // The cell at a data row (0 = first data row) and column; empty past a ragged row's end.
  [[nodiscard]] std::string_view cell(std::size_t row, std::size_t column) const noexcept;
  [[nodiscard]] bool has_cell(std::size_t row, std::size_t column) const noexcept {
    return row < rows_ && column < titles_.size();
  }
  [[nodiscard]] std::optional<std::size_t> column(std::string_view title) const noexcept;
  // O(1) after the column's key index is built on first use (thread-safe).
  [[nodiscard]] DataKeyMatch find_key(std::size_t column, std::string_view key) const;
  // Factorize (6.1): the first-seen order of this row's distinct value in the column.
  [[nodiscard]] std::optional<std::size_t> factor(std::size_t column, std::size_t row) const;

 private:
  struct KeyIndex final {
    std::unordered_map<std::string_view, std::size_t> first;
    std::unordered_map<std::string_view, bool> duplicate;
    std::vector<std::size_t> factors;
  };
  const KeyIndex& key_index(std::size_t column) const;

  bool header_{};
  bool keyed_{};
  std::shared_ptr<const DataJson> json_;
  std::size_t rows_{};
  std::string text_;
  std::vector<std::uint32_t> offsets_;  // rows_ * columns + 1 boundaries into text_.
  std::vector<std::string> titles_;
  std::vector<std::string> first_record_;
  std::unordered_map<std::string_view, std::size_t> title_index_;
  mutable std::mutex index_mutex_;
  mutable std::vector<std::unique_ptr<KeyIndex>> key_indexes_;
};

// Parse options. Unset delimiter/encoding/decimal are detected (4.4); set values are used as
// stored (a stored source never re-detects on Reload).
struct DataParseOptions final {
  DataFormat format{DataFormat::csv};
  bool header{true};
  std::optional<DataDelimiter> delimiter;
  std::optional<DataEncoding> encoding;
  std::optional<DataDecimal> decimal;
  std::optional<std::string> records_path;  // JSON only (4.5).
  friend bool operator==(const DataParseOptions&, const DataParseOptions&) = default;
};

struct DataParseResult final {
  std::shared_ptr<const DataTable> table;  // Null on failure.
  // The values used, detected or given, so a new source can store them resolved.
  DataDelimiter delimiter{DataDelimiter::comma};
  DataEncoding encoding{DataEncoding::utf8};
  DataDecimal decimal{DataDecimal::point};
  std::string records_path;
  std::vector<std::string> warnings;
  std::string error;  // Set on failure ("Unsupported format", too many cells, ...).
};

// Parses CSV, TSV or JSON bytes. Runs on any thread. A `.tsv` format forces tab.
[[nodiscard]] DataParseResult parse_data_table(std::span<const std::uint8_t> bytes, const DataParseOptions&);
// Detection helpers, exposed for tests and the "Detect again" action.
[[nodiscard]] DataEncoding detect_data_encoding(std::span<const std::uint8_t> bytes) noexcept;
[[nodiscard]] std::string decode_data_text(std::span<const std::uint8_t> bytes, DataEncoding);
[[nodiscard]] DataDelimiter detect_data_delimiter(std::string_view text);
// Splits text into records (RFC 4180: quoted delimiters, "" and line breaks; CRLF/LF/CR).
// `limit` stops after that many records (0 = all). Cells over kDataCellMaxBytes are truncated
// at a code point boundary and counted in `truncated`.
[[nodiscard]] std::vector<std::vector<std::string>> split_data_records(std::string_view text, char delimiter,
    std::size_t limit = 0, std::size_t* truncated = nullptr);
[[nodiscard]] DataDecimal detect_data_decimal(const std::vector<std::vector<std::string>>& records, bool header);
// Column title of position `column` without a header: A, B, … Z, AA, AB, …
[[nodiscard]] std::string data_column_letters(std::size_t column);

}  // namespace vecto::core
