// The parsed Data Source table (docs/features/data-sources.md 3.2, 4.4, 6.1).
#include "vecto/core/data_table.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace vecto::core {
namespace {

std::string_view trimmed(std::string_view text) noexcept {
  const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (!text.empty() && space(text.front())) text.remove_prefix(1);
  while (!text.empty() && space(text.back())) text.remove_suffix(1);
  return text;
}

std::string lowered(std::string_view text) {
  std::string result(text);
  for (auto& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return result;
}

// Unique titles (4.4): trimmed, empty -> "Column C", repeats -> "Name (2)", "Name (3)".
std::vector<std::string> unique_titles(std::vector<std::string> titles) {
  std::vector<std::string> result;
  result.reserve(titles.size());
  for (std::size_t column = 0; column < titles.size(); ++column) {
    std::string title(trimmed(titles[column]));
    if (title.empty()) title = "Column " + data_column_letters(column);
    auto candidate = title;
    for (int copy = 2; std::ranges::find(result, candidate) != result.end(); ++copy)
      candidate = title + " (" + std::to_string(copy) + ")";
    result.push_back(std::move(candidate));
  }
  return result;
}

}  // namespace

std::string_view data_format_name(DataFormat format) noexcept {
  switch (format) {
    case DataFormat::csv: return "csv";
    case DataFormat::tsv: return "tsv";
    case DataFormat::json: return "json";
    case DataFormat::unknown: return "unknown";
  }
  return "unknown";
}

std::string_view data_delimiter_name(DataDelimiter delimiter) noexcept {
  switch (delimiter) {
    case DataDelimiter::comma: return "comma";
    case DataDelimiter::semicolon: return "semicolon";
    case DataDelimiter::tab: return "tab";
    case DataDelimiter::pipe: return "pipe";
  }
  return "comma";
}

std::string_view data_encoding_name(DataEncoding encoding) noexcept {
  switch (encoding) {
    case DataEncoding::utf8: return "utf8";
    case DataEncoding::utf16le: return "utf16le";
    case DataEncoding::utf16be: return "utf16be";
    case DataEncoding::windows1252: return "windows1252";
  }
  return "utf8";
}

std::string_view data_decimal_name(DataDecimal decimal) noexcept {
  return decimal == DataDecimal::comma ? "comma" : "point";
}

std::optional<DataFormat> data_format_from_name(std::string_view name) noexcept {
  for (const auto format : {DataFormat::csv, DataFormat::tsv, DataFormat::json, DataFormat::unknown})
    if (data_format_name(format) == name) return format;
  return std::nullopt;
}

std::optional<DataDelimiter> data_delimiter_from_name(std::string_view name) noexcept {
  for (const auto delimiter : {DataDelimiter::comma, DataDelimiter::semicolon, DataDelimiter::tab, DataDelimiter::pipe})
    if (data_delimiter_name(delimiter) == name) return delimiter;
  return std::nullopt;
}

std::optional<DataEncoding> data_encoding_from_name(std::string_view name) noexcept {
  for (const auto encoding : {DataEncoding::utf8, DataEncoding::utf16le, DataEncoding::utf16be, DataEncoding::windows1252})
    if (data_encoding_name(encoding) == name) return encoding;
  return std::nullopt;
}

std::optional<DataDecimal> data_decimal_from_name(std::string_view name) noexcept {
  if (name == "point") return DataDecimal::point;
  if (name == "comma") return DataDecimal::comma;
  return std::nullopt;
}

char data_delimiter_char(DataDelimiter delimiter) noexcept {
  switch (delimiter) {
    case DataDelimiter::comma: return ',';
    case DataDelimiter::semicolon: return ';';
    case DataDelimiter::tab: return '\t';
    case DataDelimiter::pipe: return '|';
  }
  return ',';
}

DataFormat data_format_from_path(std::string_view path) noexcept {
  const auto dot = path.find_last_of('.');
  const auto slash = path.find_last_of("/\\");
  if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) return DataFormat::csv;
  const auto extension = lowered(path.substr(dot + 1));
  if (extension == "tsv" || extension == "tab") return DataFormat::tsv;
  if (extension == "json") return DataFormat::json;
  return DataFormat::csv;
}

std::string data_column_letters(std::size_t column) {
  std::string letters;
  for (std::size_t value = column + 1; value > 0; value = (value - 1) / 26)
    letters.insert(letters.begin(), static_cast<char>('A' + (value - 1) % 26));
  return letters;
}

DataTable::DataTable(std::vector<std::vector<std::string>> records, bool header, std::shared_ptr<const DataJson> json,
                     bool keyed)
    : header_(header), keyed_(keyed), json_(std::move(json)) {
  std::size_t columns = 0;
  for (const auto& record : records) columns = std::max(columns, record.size());
  if (!records.empty()) first_record_ = records.front();
  if (header && !records.empty()) {
    auto titles = records.front();
    titles.resize(columns);
    titles_ = unique_titles(std::move(titles));
  } else {
    titles_.reserve(columns);
    for (std::size_t column = 0; column < columns; ++column) titles_.push_back(data_column_letters(column));
  }
  const std::size_t first = header && !records.empty() ? 1 : 0;
  rows_ = records.size() - first;
  std::size_t bytes = 0;
  for (std::size_t row = first; row < records.size(); ++row)
    for (const auto& cell : records[row]) bytes += cell.size();
  text_.reserve(bytes);
  offsets_.reserve(rows_ * columns + 1);
  offsets_.push_back(0);
  for (std::size_t row = first; row < records.size(); ++row) {
    for (std::size_t column = 0; column < columns; ++column) {
      if (column < records[row].size()) text_ += records[row][column];
      offsets_.push_back(static_cast<std::uint32_t>(text_.size()));
    }
  }
  for (std::size_t column = 0; column < titles_.size(); ++column) title_index_.emplace(titles_[column], column);
  key_indexes_.resize(columns);
}

std::string_view DataTable::cell(std::size_t row, std::size_t column) const noexcept {
  if (!has_cell(row, column)) return {};
  const auto at = row * titles_.size() + column;
  return std::string_view(text_).substr(offsets_[at], offsets_[at + 1] - offsets_[at]);
}

std::optional<std::size_t> DataTable::column(std::string_view title) const noexcept {
  const auto found = title_index_.find(title);
  if (found == title_index_.end()) return std::nullopt;
  return found->second;
}

const DataTable::KeyIndex& DataTable::key_index(std::size_t column) const {
  const std::scoped_lock lock(index_mutex_);
  auto& slot = key_indexes_[column];
  if (slot) return *slot;
  auto index = std::make_unique<KeyIndex>();
  index->factors.reserve(rows_);
  std::unordered_map<std::string_view, std::size_t> order;
  for (std::size_t row = 0; row < rows_; ++row) {
    const auto value = cell(row, column);
    const auto [first, inserted] = index->first.emplace(value, row);
    if (!inserted) index->duplicate[value] = true;
    const auto [seen, added] = order.emplace(value, order.size());
    index->factors.push_back(seen->second);
  }
  slot = std::move(index);
  return *slot;
}

DataKeyMatch DataTable::find_key(std::size_t column, std::string_view key) const {
  if (column >= titles_.size()) return {};
  const auto& index = key_index(column);
  DataKeyMatch match;
  if (const auto found = index.first.find(key); found != index.first.end()) match.row = found->second;
  match.duplicate = index.duplicate.contains(key);
  return match;
}

std::optional<std::size_t> DataTable::factor(std::size_t column, std::size_t row) const {
  if (!has_cell(row, column)) return std::nullopt;
  return key_index(column).factors[row];
}

}  // namespace vecto::core
