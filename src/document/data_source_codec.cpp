// Codec of document.data (docs/features/data-sources.md 3.1, 3.3, 12).
#include "data_source_codec.hpp"

#include "icc_profile_codec.hpp"
#include "vecto/color/icc.hpp"
#include "vecto/core/data_table.hpp"

#include <cmath>
#include <iomanip>

namespace vecto::core {
namespace {

std::string escaped(std::string_view value) {
  static constexpr char hex[] = "0123456789abcdef";
  std::string result;
  result.reserve(value.size());
  for (const unsigned char c : value) {
    if (c == '"') result += "\\\"";
    else if (c == '\\') result += "\\\\";
    else if (c == '\n') result += "\\n";
    else if (c == '\r') result += "\\r";
    else if (c == '\t') result += "\\t";
    else if (c < 0x20) {
      result += "\\u00";
      result += hex[c >> 4];
      result += hex[c & 15];
    } else {
      result += static_cast<char>(c);
    }
  }
  return result;
}

// Base64 without the ICC size bound (that helper bounds decoding to ICC profiles).
std::optional<std::vector<std::uint8_t>> from_base64(std::string_view text) {
  const auto decode = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
  };
  if (text.size() % 4 != 0 || text.size() / 4 * 3 > kDataSourceMaxEmbeddedBytes + 2) return std::nullopt;
  std::vector<std::uint8_t> bytes;
  bytes.reserve(text.size() / 4 * 3);
  for (std::size_t at = 0; at < text.size(); at += 4) {
    std::uint32_t chunk = 0;
    int padding = 0;
    for (std::size_t part = 0; part < 4; ++part) {
      const char c = text[at + part];
      if (c == '=' && at + 4 == text.size() && part >= 2) {
        ++padding;
        chunk <<= 6;
        continue;
      }
      const auto value = decode(c);
      if (value < 0 || padding > 0) return std::nullopt;
      chunk = chunk << 6 | static_cast<std::uint32_t>(value);
    }
    bytes.push_back(static_cast<std::uint8_t>(chunk >> 16));
    if (padding < 2) bytes.push_back(static_cast<std::uint8_t>(chunk >> 8));
    if (padding < 1) bytes.push_back(static_cast<std::uint8_t>(chunk));
  }
  return bytes;
}

bool text(const Json& object, std::string_view key, std::string& out, bool optional = false) {
  const auto* value = object.member(key);
  if (!value) return optional;
  if (value->kind != Json::Kind::string) return false;
  out = value->string;
  return true;
}

bool flag(const Json& object, std::string_view key, bool& out) {
  const auto* value = object.member(key);
  if (!value) return true;
  if (value->kind != Json::Kind::boolean) return false;
  out = value->boolean;
  return true;
}

// An optional enum by name; an unknown format name is kept as `unknown` (reports "Unsupported
// format"); other unknown names fail.
template <class Parse, class Value>
bool named(const Json& object, std::string_view key, Value& out, Parse parse) {
  std::string name;
  if (!object.member(key)) return true;
  if (!text(object, key, name)) return false;
  const auto parsed = parse(name);
  if (!parsed) return false;
  out = *parsed;
  return true;
}

}  // namespace

void write_data_sources(std::ostream& stream, std::span<const DataSourceIntent> sources) {
  if (sources.empty()) return;
  stream << ",\n  \"data\": [";
  for (std::size_t at = 0; at < sources.size(); ++at) {
    const auto& source = sources[at];
    stream << (at ? "," : "") << "\n    {\"id\": \"" << escaped(source.id.text()) << "\", \"name\": \""
           << escaped(source.name) << "\"";
    if (!source.url.empty()) {
      stream << ", \"url\": \"" << escaped(source.url) << "\"";
    } else {
      stream << ", \"locator\": \"" << escaped(source.locator) << "\", \"relative_path\": "
             << (source.relative_path ? "true" : "false");
    }
    stream << ", \"format\": \"" << data_format_name(source.format) << "\", \"header\": "
           << (source.header ? "true" : "false") << ", \"delimiter\": \"" << data_delimiter_name(source.delimiter)
           << "\", \"encoding\": \"" << data_encoding_name(source.encoding) << "\", \"decimal\": \""
           << data_decimal_name(source.decimal) << "\", \"reload\": \"" << data_reload_mode_name(source.reload)
           << "\", \"poll_seconds\": " << std::setprecision(17) << source.poll_seconds;
    if (!source.records_path.empty()) stream << ", \"records_path\": \"" << escaped(source.records_path) << "\"";
    if (!source.files_folder.empty())
      stream << ", \"files_folder\": \"" << escaped(source.files_folder) << "\", \"files_folder_relative\": "
             << (source.files_folder_relative ? "true" : "false");
    if (source.data) {
      stream << ", \"digest\": \"" << source.data->digest << "\"";
      if (!source.data->bytes.empty() && source.data->bytes.size() <= kDataSourceMaxEmbeddedBytes)
        stream << ", \"bytes\": \"" << icc_bytes_base64(source.data->bytes) << "\"";
    }
    stream << '}';
  }
  stream << "\n  ]";
}

bool read_data_sources(const Json& root, std::vector<DataSourceIntent>& sources, std::string& error) {
  const auto* list = root.member("data");
  if (!list) return true;
  if (list->kind != Json::Kind::array || list->array.size() > 4096) {
    error = "Invalid data sources";
    return false;
  }
  for (const auto& json : list->array) {
    DataSourceIntent source;
    std::string id;
    std::string format;
    std::string digest;
    std::string base64;
    const auto* poll = json.member("poll_seconds");
    const bool ok = json.kind == Json::Kind::object && text(json, "id", id) && text(json, "name", source.name, true) &&
        text(json, "locator", source.locator, true) && flag(json, "relative_path", source.relative_path) &&
        text(json, "url", source.url, true) && flag(json, "header", source.header) &&
        text(json, "format", format, true) &&
        named(json, "delimiter", source.delimiter, data_delimiter_from_name) &&
        named(json, "encoding", source.encoding, data_encoding_from_name) &&
        named(json, "decimal", source.decimal, data_decimal_from_name) &&
        named(json, "reload", source.reload, data_reload_mode_from_name) &&
        (!poll || poll->kind == Json::Kind::number) && text(json, "files_folder", source.files_folder, true) &&
        text(json, "records_path", source.records_path, true) &&
        flag(json, "files_folder_relative", source.files_folder_relative) && text(json, "digest", digest, true) &&
        text(json, "bytes", base64, true);
    if (!ok) {
      error = "Invalid data source";
      return false;
    }
    source.id = Uuid{id};
    if (poll) source.poll_seconds = poll->number;
    // Formats from newer versions are kept readable as "Unsupported format".
    source.format = format.empty() ? DataFormat::csv : data_format_from_name(format).value_or(DataFormat::unknown);
    if (!digest.empty()) {
      auto value = std::make_shared<DataSourceBytes>();
      value->digest = digest;
      if (!base64.empty()) {
        auto bytes = from_base64(base64);
        if (!bytes || color::icc::sha256_hex(*bytes) != digest) {
          error = "Data source bytes do not match their digest";
          return false;
        }
        value->bytes = std::move(*bytes);
      }
      source.data.value = std::move(value);
    }
    if (!valid_data_source(source)) {
      error = "Invalid data source";
      return false;
    }
    sources.push_back(std::move(source));
  }
  return true;
}

}  // namespace vecto::core
