// CSV/TSV parsing and detection, and JSON tables (docs/features/data-sources.md 4.4, 4.5, 10.2).
#include "vecto/core/data_cell_conversion.hpp"
#include "vecto/core/data_table.hpp"

#include <algorithm>
#include <array>
#include <map>

namespace vecto::core {
namespace {

void append_utf8(std::string& out, std::uint32_t code) {
  if (code < 0x80) {
    out += static_cast<char>(code);
  } else if (code < 0x800) {
    out += static_cast<char>(0xC0 | (code >> 6));
    out += static_cast<char>(0x80 | (code & 0x3F));
  } else if (code < 0x10000) {
    out += static_cast<char>(0xE0 | (code >> 12));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (code & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (code >> 18));
    out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (code & 0x3F));
  }
}

bool valid_utf8_bytes(std::span<const std::uint8_t> bytes) noexcept {
  std::size_t at = 0;
  while (at < bytes.size()) {
    const auto lead = bytes[at];
    std::size_t length = 1;
    if (lead >= 0xF0 && lead <= 0xF4) length = 4;
    else if (lead >= 0xE0) length = lead < 0xF0 ? 3 : 0;
    else if (lead >= 0xC2) length = 2;
    else if (lead >= 0x80) length = 0;
    if (length == 0 || at + length > bytes.size()) return false;
    for (std::size_t next = 1; next < length; ++next)
      if ((bytes[at + next] & 0xC0) != 0x80) return false;
    at += length;
  }
  return true;
}

// Windows-1252 bytes 0x80..0x9F; other bytes map to the same Unicode code point.
constexpr std::array<std::uint16_t, 32> kWindows1252High{
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};

std::string decode_utf16(std::span<const std::uint8_t> bytes, bool little) {
  std::string out;
  out.reserve(bytes.size());
  const auto unit = [&](std::size_t at) -> std::uint32_t {
    return little ? bytes[at] | (bytes[at + 1] << 8) : (bytes[at] << 8) | bytes[at + 1];
  };
  for (std::size_t at = 0; at + 1 < bytes.size(); at += 2) {
    std::uint32_t code = unit(at);
    if (code >= 0xD800 && code < 0xDC00 && at + 3 < bytes.size()) {
      const auto low = unit(at + 2);
      if (low >= 0xDC00 && low < 0xE000) {
        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        at += 2;
      } else {
        code = 0xFFFD;
      }
    } else if (code >= 0xD800 && code < 0xE000) {
      code = 0xFFFD;
    }
    append_utf8(out, code);
  }
  return out;
}

// Truncates `cell` to the cap at a code point boundary.
bool cap_cell(std::string& cell) {
  if (cell.size() <= kDataCellMaxBytes) return false;
  auto end = kDataCellMaxBytes;
  while (end > 0 && (static_cast<unsigned char>(cell[end]) & 0xC0) == 0x80) --end;
  cell.resize(end);
  return true;
}

bool empty_record(const std::vector<std::string>& record) {
  return std::ranges::all_of(record, [](const std::string& cell) { return cell.empty(); });
}

void warn_truncated(DataParseResult& result, std::size_t truncated) {
  if (truncated > 0)
    result.warnings.push_back(std::to_string(truncated) + " cells were longer than 65,536 bytes and were cut");
}

// JSON (4.5). The encoding follows the bytes and numbers always use a point, whatever the source
// stores: the format fixes both.
void parse_json(std::span<const std::uint8_t> bytes, const DataParseOptions& options, DataParseResult& result) {
  result.encoding = detect_data_encoding(bytes);
  result.delimiter = options.delimiter.value_or(DataDelimiter::comma);
  auto json = DataJson::parse(decode_data_text(bytes, result.encoding), result.error);
  if (!json) return;
  result.records_path = options.records_path ? *options.records_path : detect_data_json_records(*json);
  auto rows = data_json_rows(*json, result.records_path, kDataTableMaxCells);
  if (!rows.error.empty()) {
    result.error = std::move(rows.error);
    return;
  }
  std::size_t truncated = 0;
  for (auto& record : rows.records)
    for (auto& cell : record)
      if (cap_cell(cell)) ++truncated;
  warn_truncated(result, truncated);
  result.table = std::make_shared<const DataTable>(std::move(rows.records), rows.titled || options.header,
                                                   std::move(json), rows.titled);
}

}  // namespace

DataEncoding detect_data_encoding(std::span<const std::uint8_t> bytes) noexcept {
  if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) return DataEncoding::utf8;
  if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) return DataEncoding::utf16le;
  if (bytes.size() >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF) return DataEncoding::utf16be;
  return valid_utf8_bytes(bytes) ? DataEncoding::utf8 : DataEncoding::windows1252;
}

std::string decode_data_text(std::span<const std::uint8_t> bytes, DataEncoding encoding) {
  // A UTF-8 byte order mark says what the bytes are, whatever encoding the source had before.
  if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) encoding = DataEncoding::utf8;
  switch (encoding) {
    case DataEncoding::utf8: {
      if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) bytes = bytes.subspan(3);
      if (valid_utf8_bytes(bytes)) return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
      // A stored UTF-8 source whose new bytes are not UTF-8: keep it readable.
      return decode_data_text(bytes, DataEncoding::windows1252);
    }
    case DataEncoding::utf16le:
    case DataEncoding::utf16be: {
      const bool little = encoding == DataEncoding::utf16le;
      if (bytes.size() >= 2 && ((little && bytes[0] == 0xFF && bytes[1] == 0xFE) || (!little && bytes[0] == 0xFE && bytes[1] == 0xFF)))
        bytes = bytes.subspan(2);
      return decode_utf16(bytes, little);
    }
    case DataEncoding::windows1252: {
      std::string out;
      out.reserve(bytes.size());
      for (const auto byte : bytes)
        append_utf8(out, byte >= 0x80 && byte < 0xA0 ? kWindows1252High[byte - 0x80] : byte);
      return out;
    }
  }
  return {};
}

std::vector<std::vector<std::string>> split_data_records(std::string_view text, char delimiter, std::size_t limit,
                                                         std::size_t* truncated) {
  std::vector<std::vector<std::string>> records;
  std::vector<std::string> record;
  std::string cell;
  bool quoted = false;
  bool was_quoted = false;
  bool any = false;  // the current record has content or a delimiter
  const auto end_cell = [&] {
    if (cap_cell(cell) && truncated) ++*truncated;
    record.push_back(std::move(cell));
    cell.clear();
    was_quoted = false;
  };
  const auto end_record = [&] {
    end_cell();
    records.push_back(std::move(record));
    record.clear();
    any = false;
  };
  for (std::size_t at = 0; at < text.size(); ++at) {
    if (limit != 0 && records.size() >= limit) return records;
    const char c = text[at];
    if (quoted) {
      if (c == '"') {
        if (at + 1 < text.size() && text[at + 1] == '"') {
          cell += '"';
          ++at;
        } else {
          quoted = false;
        }
      } else {
        cell += c;
      }
      continue;
    }
    if (c == '"' && cell.empty() && !was_quoted) {
      quoted = true;
      was_quoted = true;
      any = true;
    } else if (c == delimiter) {
      end_cell();
      any = true;
    } else if (c == '\r' || c == '\n') {
      if (c == '\r' && at + 1 < text.size() && text[at + 1] == '\n') ++at;
      end_record();
    } else {
      cell += c;
      any = true;
    }
  }
  if (any || !cell.empty() || !record.empty()) end_record();
  if (limit != 0 && records.size() > limit) records.resize(limit);
  return records;
}

DataDelimiter detect_data_delimiter(std::string_view text) {
  DataDelimiter best = DataDelimiter::comma;
  std::size_t best_score = 0;
  std::size_t best_columns = 0;
  for (const auto candidate : {DataDelimiter::comma, DataDelimiter::semicolon, DataDelimiter::tab, DataDelimiter::pipe}) {
    const auto records = split_data_records(text, data_delimiter_char(candidate), kDataDetectRecords);
    std::map<std::size_t, std::size_t> counts;
    for (const auto& record : records)
      if (!empty_record(record)) ++counts[record.size()];
    // The most consistent column count above 1; ties prefer more columns.
    for (const auto& [columns, score] : counts) {
      if (columns < 2) continue;
      if (score > best_score || (score == best_score && columns > best_columns)) {
        best = candidate;
        best_score = score;
        best_columns = columns;
      }
    }
  }
  return best;
}

DataDecimal detect_data_decimal(const std::vector<std::vector<std::string>>& records, bool header) {
  std::size_t point = 0;
  std::size_t comma = 0;
  for (std::size_t row = header ? 1 : 0; row < records.size(); ++row) {
    for (const auto& cell : records[row]) {
      const bool as_point = parse_data_number(cell, DataDecimal::point).has_value();
      const bool as_comma = parse_data_number(cell, DataDecimal::comma).has_value();
      if (as_point && !as_comma) ++point;
      if (as_comma && !as_point) ++comma;
    }
  }
  return comma > point ? DataDecimal::comma : DataDecimal::point;
}

DataParseResult parse_data_table(std::span<const std::uint8_t> bytes, const DataParseOptions& options) {
  DataParseResult result;
  if (options.format == DataFormat::unknown) {
    result.error = "Unsupported format";
    return result;
  }
  if (bytes.size() > kDataSourceMaxBytes) {
    result.error = "The data is larger than 64 MiB";
    return result;
  }
  if (options.format == DataFormat::json) {
    parse_json(bytes, options, result);
    return result;
  }
  result.encoding = options.encoding.value_or(detect_data_encoding(bytes));
  const auto text = decode_data_text(bytes, result.encoding);
  if (options.format == DataFormat::tsv) result.delimiter = DataDelimiter::tab;
  else result.delimiter = options.delimiter.value_or(detect_data_delimiter(text));
  std::size_t truncated = 0;
  auto records = split_data_records(text, data_delimiter_char(result.delimiter), 0, &truncated);
  while (!records.empty() && empty_record(records.back())) records.pop_back();
  std::size_t columns = 0;
  for (const auto& record : records) columns = std::max(columns, record.size());
  if (columns > 0 && records.size() > kDataTableMaxCells / columns) {
    result.error = "The table has more than 4 million cells";
    return result;
  }
  result.decimal = options.decimal.value_or(detect_data_decimal(records, options.header));
  warn_truncated(result, truncated);
  result.table = std::make_shared<const DataTable>(std::move(records), options.header);
  return result;
}

}  // namespace vecto::core
