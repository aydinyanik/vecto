#include "vecto/core/barcode.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "serialization_json_value.hpp"

#include <charconv>
#include <cmath>
#include <sstream>
#include <system_error>

namespace vecto::core {
namespace {
#include "serialization_json.hpp"

void quoted(std::ostream& stream, std::string_view text) {
  constexpr char hex[] = "0123456789abcdef";
  stream << '"';
  for (const unsigned char byte : text) {
    if (byte == '"' || byte == '\\') {
      stream << '\\' << static_cast<char>(byte);
    } else if (byte < 32) {
      stream << "\\u00" << hex[byte >> 4] << hex[byte & 15];
    } else {
      stream << static_cast<char>(byte);
    }
  }
  stream << '"';
}
}

std::string barcode_segments_json(const BarcodeIntent& intent) {
  std::ostringstream stream;
  stream << '[';
  bool first = true;
  for (const auto& segment : intent.segments) {
    if (!first) {
      stream << ',';
    }
    first = false;
    stream << "{\"text\":";
    quoted(stream, segment.text);
    stream << ",\"eci\":" << segment.eci << '}';
  }
  stream << ']';
  return stream.str();
}

bool set_barcode_segments(BarcodeIntent& intent, std::string_view json, std::string& error) {
  if (json.size() > 200000) {
    error = "Barcode segment input is too large";
    return false;
  }
  Json value;
  if (!JsonParser(json).parse(value, error)) {
    return false;
  }
  if (value.kind != Json::Kind::array || value.array.size() > 255) {
    error = "Barcode segments must be an array containing at most 255 additional segments";
    return false;
  }
  std::vector<BarcodeSegment> segments;
  std::size_t bytes = 0;
  for (const auto& entry : value.array) {
    const auto* text = entry.member("text");
    const auto* eci = entry.member("eci");
    if (entry.kind != Json::Kind::object || entry.object.size() != 2 || !text || !eci ||
        text->kind != Json::Kind::string || eci->kind != Json::Kind::number ||
        eci->number < 0 || eci->number > 999999 || std::floor(eci->number) != eci->number ||
        text->string.find('\0') != std::string::npos || !valid_utf8(text->string)) {
      error = "Each Barcode segment requires UTF-8 text and an integer ECI between 0 and 999999";
      return false;
    }
    bytes += text->string.size();
    if (bytes > 17400) {
      error = "Barcode segments exceed the encoder's data capacity";
      return false;
    }
    segments.push_back({text->string, static_cast<int>(eci->number)});
  }
  intent.segments = std::move(segments);
  return true;
}

}  // namespace vecto::core
