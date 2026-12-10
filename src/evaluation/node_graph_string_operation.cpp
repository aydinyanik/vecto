#include "vecto/core/node_graph.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
template<class T> std::string decimal(T value) {
  char buffer[128];
  const auto result = std::to_chars(std::begin(buffer), std::end(buffer), value);
  return result.ec == std::errc{} ? std::string(buffer, result.ptr) : std::string{};
}
std::optional<std::string> string_value(const GraphValue& value) {
  return std::visit([](const auto& v) -> std::optional<std::string> {
    using T = std::decay_t<decltype(v)>;
    // Every branch returns, so no instantiation ends in unreachable code.
    if constexpr (std::is_same_v<T, std::string>) {
      if (valid_graph_string(v)) return v;
      return {};
    } else if constexpr (std::is_same_v<T, bool>) {
      return v ? "true" : "false";
    } else if constexpr (std::is_same_v<T, std::int64_t>) {
      return decimal(v);
    } else if constexpr (std::is_same_v<T, double>) {
      if (std::isfinite(v)) return decimal(v);
      return {};
    } else if constexpr (std::is_same_v<T, Point>) {
      if (std::isfinite(v.x) && std::isfinite(v.y)) return "Vector2(" + decimal(v.x) + ", " + decimal(v.y) + ')';
      return {};
    } else if constexpr (std::is_same_v<T, Color>) {
      if (valid_color(v)) {
        const auto c = color_in_space(v, ColorSpace::linear_srgb);
        return "Color(" + decimal(c.red) + ", " + decimal(c.green) + ", " + decimal(c.blue) + ", " + decimal(c.alpha) + ')';
      }
      return {};
    } else {
      return {};
    }
  }, value);
}
bool append(std::string& output, std::string_view part) {
  if (part.size() > kGraphStringLimit - output.size()) return false;
  output.append(part); return true;
}
bool unsigned_decimal(std::string_view text, unsigned& value, unsigned maximum) {
  if (text.empty() || text.front() < '0' || text.front() > '9') return false;
  const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
  return result.ec == std::errc{} && result.ptr == text.data() + text.size() && value <= maximum;
}
std::optional<std::string> formatted_value(const GraphValue& value, std::string_view spec) {
  if (spec.empty()) return string_value(value);
  // Deliberately small, deterministic formatting language: [.precision]f or [width]d.
  std::ostringstream out; out.imbue(std::locale::classic());
  unsigned amount{};
  if (spec.front() == '.' && spec.back() == 'f' && unsigned_decimal(spec.substr(1, spec.size() - 2), amount, 15)) {
    out << std::fixed << std::setprecision(amount);
    if (const auto* number = std::get_if<double>(&value); number && std::isfinite(*number)) out << *number;
    else if (const auto* integer = std::get_if<std::int64_t>(&value)) out << static_cast<double>(*integer);
    else return {};
  } else if (spec.back() == 'd') {
    const auto* integer = std::get_if<std::int64_t>(&value);
    const auto width = spec.substr(0, spec.size() - 1);
    if (!integer || (!width.empty() && !unsigned_decimal(width, amount, 128))) return {};
    if (!width.empty() && width.front() == '0') out << std::internal << std::setfill('0');
    out << std::setw(amount) << *integer;
  } else return {};
  return out.str();
}
std::optional<std::string> format_string(std::string_view pattern, const std::vector<GraphValue>& args, std::string& error) {
  std::string result;
  const auto add = [&](std::string_view part) {
    if (append(result, part)) return true;
    error = "Format result exceeds 65,536 bytes."; return false;
  };
  for (std::size_t i = 0; i < pattern.size();) {
    const char ch = pattern[i++];
    if (ch != '{' && ch != '}') { if (!add(std::string_view(&ch, 1))) return {}; continue; }
    if (i < pattern.size() && pattern[i] == ch) {
      ++i; if (!add(std::string_view(&ch, 1))) return {}; continue;
    }
    if (ch == '}') { error = "Format: escape a literal closing brace as }}."; return {}; }
    const auto end = pattern.find('}', i);
    if (end == std::string_view::npos) { error = "Format: missing closing brace."; return {}; }
    const auto field = pattern.substr(i, end - i);
    if (field.empty() || field.front() < '0' || field.front() > '3' || (field.size() > 1 && field[1] != ':')) {
      error = "Format: use {0} through {3}, optionally with :.2f or :04d."; return {};
    }
    const auto value = formatted_value(args[1 + field.front() - '0'], field.size() > 1 ? field.substr(2) : std::string_view{});
    if (!value) { error = "Format: invalid value/specifier. Use :.0f through :.15f for numbers, or :04d for integers."; return {}; }
    if (!add(*value)) return {};
    i = end + 1;
  }
  return result;
}
std::vector<std::size_t> character_offsets(std::string_view text) {
  std::vector<std::size_t> offsets;
  for (std::size_t i = 0; i < text.size(); ++i)
    if ((static_cast<unsigned char>(text[i]) & 0xc0) != 0x80) offsets.push_back(i);
  offsets.push_back(text.size()); return offsets;
}
bool whitespace(std::string_view character) {
  std::uint32_t code = static_cast<unsigned char>(character.front());
  if (character.size() > 1) {
    code &= (1u << (7 - character.size())) - 1;
    for (std::size_t i = 1; i < character.size(); ++i) code = (code << 6) | (static_cast<unsigned char>(character[i]) & 0x3f);
  }
  return (code >= 9 && code <= 13) || code == 32 || code == 0x85 || code == 0xa0 || code == 0x1680 ||
      (code >= 0x2000 && code <= 0x200a) || code == 0x2028 || code == 0x2029 || code == 0x202f || code == 0x205f || code == 0x3000;
}
std::optional<std::size_t> index_value(const GraphValue& value) {
  if (const auto* n = std::get_if<double>(&value); n && std::isfinite(*n) && *n >= 0 && *n <= kGraphStringLimit)
    return static_cast<std::size_t>(*n);
  if (const auto* n = std::get_if<std::int64_t>(&value); n && *n >= 0 && *n <= static_cast<std::int64_t>(kGraphStringLimit))
    return static_cast<std::size_t>(*n);
  return {};
}
}
std::optional<GraphValue> graph_string_operation(PropertyGraphNodeKind kind, const std::vector<GraphValue>& args, std::string& error) {
  using K = PropertyGraphNodeKind;
  const auto fail = [&](std::string message) -> std::optional<GraphValue> { error = std::move(message); return {}; };
  if (args.size() != graph_node_type(kind)->input_count || args.empty()) return fail("Missing string node inputs.");
  if (kind == K::to_string) {
    if (const auto value = string_value(args[0])) return *value;
    return fail("Cannot convert an invalid or oversized value to String.");
  }
  for (std::size_t port = 0; port < args.size(); ++port) if (graph_string_input(kind, port) && (kind != K::format || port == 0)) {
    const auto* text = std::get_if<std::string>(&args[port]);
    if (!text || !valid_graph_string(*text)) return fail("Connect a valid UTF-8 String (up to 65,536 bytes); use To String for other types.");
  }
  const auto& text = std::get<std::string>(args[0]);
  std::string result;
  if (kind == K::format) {
    const auto value = format_string(text, args, error);
    if (!value) return {};
    return *value;
  }
  if (kind == K::concatenate) {
    result = text;
    if (!append(result, std::get<std::string>(args[1]))) return fail("String result exceeds 65,536 bytes.");
  } else if (kind == K::replace) {
    const auto& find = std::get<std::string>(args[1]); const auto& replacement = std::get<std::string>(args[2]);
    if (find.empty()) return text;
    for (std::size_t at = 0;;) {
      const auto next = text.find(find, at);
      if (!append(result, std::string_view(text).substr(at, next == std::string::npos ? next : next - at))) return fail("String result exceeds 65,536 bytes.");
      if (next == std::string::npos) break;
      if (!append(result, replacement)) return fail("String result exceeds 65,536 bytes.");
      at = next + find.size();
    }
  } else if (kind == K::uppercase || kind == K::lowercase) {
    result = text;
    for (auto& c : result) {
      if (kind == K::uppercase && c >= 'a' && c <= 'z') c -= 'a' - 'A';
      if (kind == K::lowercase && c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
  } else {
    const auto offsets = character_offsets(text);
    const auto count = offsets.size() - 1;
    if (kind == K::string_length) return static_cast<std::int64_t>(count);
    std::size_t start{}, end = count;
    if (kind == K::substring) {
      const auto first = index_value(args[1]), length = index_value(args[2]);
      if (!first || !length) return fail("Substring Start and Length must be numbers from 0 to 65,536 (Unicode code points; fractions truncate).");
      start = std::min(*first, count); end = start + std::min(*length, count - start);
    } else if (kind == K::trim) {
      const auto space = [&](std::size_t i) { return whitespace(std::string_view(text).substr(offsets[i], offsets[i + 1] - offsets[i])); };
      while (start < end && space(start)) ++start;
      while (end > start && space(end - 1)) --end;
    } else return fail("Unsupported string operation.");
    result = text.substr(offsets[start], offsets[end] - offsets[start]);
  }
  return result;
}

}  // namespace vecto::core
