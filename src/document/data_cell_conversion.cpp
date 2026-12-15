// Cell conversions (docs/features/data-sources.md 6, 6.1, 6.3).
#include "vecto/core/data_cell_conversion.hpp"
#include "vecto/core/data_table.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>

namespace vecto::core {
namespace {

// CSS Color Module 4 named colors, sorted by name.
struct NamedColor final {
  std::string_view name;
  std::uint32_t rgb;
};
// clang-format off
constexpr std::array<NamedColor, 148> kCssColors{{
    {"aliceblue", 0xF0F8FF}, {"antiquewhite", 0xFAEBD7}, {"aqua", 0x00FFFF}, {"aquamarine", 0x7FFFD4},
    {"azure", 0xF0FFFF}, {"beige", 0xF5F5DC}, {"bisque", 0xFFE4C4}, {"black", 0x000000},
    {"blanchedalmond", 0xFFEBCD}, {"blue", 0x0000FF}, {"blueviolet", 0x8A2BE2}, {"brown", 0xA52A2A},
    {"burlywood", 0xDEB887}, {"cadetblue", 0x5F9EA0}, {"chartreuse", 0x7FFF00}, {"chocolate", 0xD2691E},
    {"coral", 0xFF7F50}, {"cornflowerblue", 0x6495ED}, {"cornsilk", 0xFFF8DC}, {"crimson", 0xDC143C},
    {"cyan", 0x00FFFF}, {"darkblue", 0x00008B}, {"darkcyan", 0x008B8B}, {"darkgoldenrod", 0xB8860B},
    {"darkgray", 0xA9A9A9}, {"darkgreen", 0x006400}, {"darkgrey", 0xA9A9A9}, {"darkkhaki", 0xBDB76B},
    {"darkmagenta", 0x8B008B}, {"darkolivegreen", 0x556B2F}, {"darkorange", 0xFF8C00}, {"darkorchid", 0x9932CC},
    {"darkred", 0x8B0000}, {"darksalmon", 0xE9967A}, {"darkseagreen", 0x8FBC8F}, {"darkslateblue", 0x483D8B},
    {"darkslategray", 0x2F4F4F}, {"darkslategrey", 0x2F4F4F}, {"darkturquoise", 0x00CED1}, {"darkviolet", 0x9400D3},
    {"deeppink", 0xFF1493}, {"deepskyblue", 0x00BFFF}, {"dimgray", 0x696969}, {"dimgrey", 0x696969},
    {"dodgerblue", 0x1E90FF}, {"firebrick", 0xB22222}, {"floralwhite", 0xFFFAF0}, {"forestgreen", 0x228B22},
    {"fuchsia", 0xFF00FF}, {"gainsboro", 0xDCDCDC}, {"ghostwhite", 0xF8F8FF}, {"gold", 0xFFD700},
    {"goldenrod", 0xDAA520}, {"gray", 0x808080}, {"green", 0x008000}, {"greenyellow", 0xADFF2F},
    {"grey", 0x808080}, {"honeydew", 0xF0FFF0}, {"hotpink", 0xFF69B4}, {"indianred", 0xCD5C5C},
    {"indigo", 0x4B0082}, {"ivory", 0xFFFFF0}, {"khaki", 0xF0E68C}, {"lavender", 0xE6E6FA},
    {"lavenderblush", 0xFFF0F5}, {"lawngreen", 0x7CFC00}, {"lemonchiffon", 0xFFFACD}, {"lightblue", 0xADD8E6},
    {"lightcoral", 0xF08080}, {"lightcyan", 0xE0FFFF}, {"lightgoldenrodyellow", 0xFAFAD2}, {"lightgray", 0xD3D3D3},
    {"lightgreen", 0x90EE90}, {"lightgrey", 0xD3D3D3}, {"lightpink", 0xFFB6C1}, {"lightsalmon", 0xFFA07A},
    {"lightseagreen", 0x20B2AA}, {"lightskyblue", 0x87CEFA}, {"lightslategray", 0x778899}, {"lightslategrey", 0x778899},
    {"lightsteelblue", 0xB0C4DE}, {"lightyellow", 0xFFFFE0}, {"lime", 0x00FF00}, {"limegreen", 0x32CD32},
    {"linen", 0xFAF0E6}, {"magenta", 0xFF00FF}, {"maroon", 0x800000}, {"mediumaquamarine", 0x66CDAA},
    {"mediumblue", 0x0000CD}, {"mediumorchid", 0xBA55D3}, {"mediumpurple", 0x9370DB}, {"mediumseagreen", 0x3CB371},
    {"mediumslateblue", 0x7B68EE}, {"mediumspringgreen", 0x00FA9A}, {"mediumturquoise", 0x48D1CC}, {"mediumvioletred", 0xC71585},
    {"midnightblue", 0x191970}, {"mintcream", 0xF5FFFA}, {"mistyrose", 0xFFE4E1}, {"moccasin", 0xFFE4B5},
    {"navajowhite", 0xFFDEAD}, {"navy", 0x000080}, {"oldlace", 0xFDF5E6}, {"olive", 0x808000},
    {"olivedrab", 0x6B8E23}, {"orange", 0xFFA500}, {"orangered", 0xFF4500}, {"orchid", 0xDA70D6},
    {"palegoldenrod", 0xEEE8AA}, {"palegreen", 0x98FB98}, {"paleturquoise", 0xAFEEEE}, {"palevioletred", 0xDB7093},
    {"papayawhip", 0xFFEFD5}, {"peachpuff", 0xFFDAB9}, {"peru", 0xCD853F}, {"pink", 0xFFC0CB},
    {"plum", 0xDDA0DD}, {"powderblue", 0xB0E0E6}, {"purple", 0x800080}, {"rebeccapurple", 0x663399},
    {"red", 0xFF0000}, {"rosybrown", 0xBC8F8F}, {"royalblue", 0x4169E1}, {"saddlebrown", 0x8B4513},
    {"salmon", 0xFA8072}, {"sandybrown", 0xF4A460}, {"seagreen", 0x2E8B57}, {"seashell", 0xFFF5EE},
    {"sienna", 0xA0522D}, {"silver", 0xC0C0C0}, {"skyblue", 0x87CEEB}, {"slateblue", 0x6A5ACD},
    {"slategray", 0x708090}, {"slategrey", 0x708090}, {"snow", 0xFFFAFA}, {"springgreen", 0x00FF7F},
    {"steelblue", 0x4682B4}, {"tan", 0xD2B48C}, {"teal", 0x008080}, {"thistle", 0xD8BFD8},
    {"tomato", 0xFF6347}, {"turquoise", 0x40E0D0}, {"violet", 0xEE82EE}, {"wheat", 0xF5DEB3},
    {"white", 0xFFFFFF}, {"whitesmoke", 0xF5F5F5}, {"yellow", 0xFFFF00}, {"yellowgreen", 0x9ACD32},
}};
// clang-format on

constexpr std::string_view kNoBreakSpace = "\xC2\xA0";
constexpr std::string_view kNarrowNoBreakSpace = "\xE2\x80\xAF";

std::string_view trim(std::string_view text) noexcept {
  for (bool changed = true; changed;) {
    changed = false;
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n')) {
      text.remove_prefix(1);
      changed = true;
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) {
      text.remove_suffix(1);
      changed = true;
    }
    for (const auto space : {kNoBreakSpace, kNarrowNoBreakSpace}) {
      if (text.starts_with(space)) {
        text.remove_prefix(space.size());
        changed = true;
      }
      if (text.ends_with(space)) {
        text.remove_suffix(space.size());
        changed = true;
      }
    }
  }
  return text;
}

bool equal_folded(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (std::size_t at = 0; at < a.size(); ++at) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    if (lower(a[at]) != lower(b[at])) return false;
  }
  return true;
}

bool digit(char c) noexcept { return c >= '0' && c <= '9'; }

// The length of a grouping mark at `text[at]`, or 0.
std::size_t group_mark(std::string_view text, std::size_t at, char other) noexcept {
  const auto rest = text.substr(at);
  if (rest.front() == other || rest.front() == ' ' || rest.front() == '\'') return 1;
  if (rest.starts_with(kNoBreakSpace)) return kNoBreakSpace.size();
  if (rest.starts_with(kNarrowNoBreakSpace)) return kNarrowNoBreakSpace.size();
  return 0;
}

int hex_digit(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::optional<Color> parse_hex(std::string_view hex) noexcept {
  if (hex.size() != 3 && hex.size() != 4 && hex.size() != 6 && hex.size() != 8) return std::nullopt;
  std::array<int, 4> channels{0, 0, 0, 255};
  const bool shorthand = hex.size() <= 4;
  const auto count = shorthand ? hex.size() : hex.size() / 2;
  for (std::size_t channel = 0; channel < count; ++channel) {
    if (shorthand) {
      const auto value = hex_digit(hex[channel]);
      if (value < 0) return std::nullopt;
      channels[channel] = value * 17;
    } else {
      const auto high = hex_digit(hex[channel * 2]);
      const auto low = hex_digit(hex[channel * 2 + 1]);
      if (high < 0 || low < 0) return std::nullopt;
      channels[channel] = high * 16 + low;
    }
  }
  return Color{channels[0] / 255.0, channels[1] / 255.0, channels[2] / 255.0, channels[3] / 255.0};
}

// rgb(255, 0, 0), rgba(255 0 0 / 50%), rgb(100%, 0%, 0%).
std::optional<Color> parse_rgb_function(std::string_view text) noexcept {
  const auto open = text.find('(');
  if (open == std::string_view::npos || !text.ends_with(')')) return std::nullopt;
  const auto name = trim(text.substr(0, open));
  if (!equal_folded(name, "rgb") && !equal_folded(name, "rgba")) return std::nullopt;
  auto body = text.substr(open + 1, text.size() - open - 2);
  std::array<double, 4> values{0, 0, 0, 1};
  std::size_t count = 0;
  while (!body.empty()) {
    body = trim(body);
    if (body.empty()) break;
    if (body.front() == ',' || body.front() == '/') {
      body.remove_prefix(1);
      continue;
    }
    const auto end = body.find_first_of(" ,/");
    auto token = body.substr(0, end);
    body = end == std::string_view::npos ? std::string_view{} : body.substr(end);
    if (count >= 4) return std::nullopt;
    const bool percent = token.ends_with('%');
    if (percent) token.remove_suffix(1);
    double value = 0;
    const auto parsed = std::from_chars(token.data(), token.data() + token.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() || !std::isfinite(value)) return std::nullopt;
    if (count < 3) value = percent ? value / 100.0 : value / 255.0;
    else if (percent) value /= 100.0;
    values[count++] = std::clamp(value, 0.0, 1.0);
  }
  if (count < 3) return std::nullopt;
  return Color{values[0], values[1], values[2], values[3]};
}

Color blend(const Color& a, const Color& b, double t) noexcept {
  return Color{a.red + (b.red - a.red) * t, a.green + (b.green - a.green) * t, a.blue + (b.blue - a.blue) * t,
               a.alpha + (b.alpha - a.alpha) * t};
}

}  // namespace

std::optional<double> parse_data_number(std::string_view cell, DataDecimal decimal) noexcept {
  auto text = trim(cell);
  if (text.empty()) return std::nullopt;
  bool percent = false;
  if (text.back() == '%') {
    percent = true;
    text = trim(text.substr(0, text.size() - 1));
  }
  const char mark = decimal == DataDecimal::comma ? ',' : '.';
  const char other = decimal == DataDecimal::comma ? '.' : ',';
  std::string normal;
  normal.reserve(text.size());
  std::size_t at = 0;
  if (at < text.size() && (text[at] == '-' || text[at] == '+')) {
    if (text[at] == '-') normal += '-';
    ++at;
  }
  // Integer digits, with optional grouping marks between groups of three.
  std::size_t digits = 0;
  std::size_t group = 0;
  bool grouped = false;
  while (at < text.size()) {
    if (digit(text[at])) {
      normal += text[at];
      ++digits;
      ++group;
      ++at;
      continue;
    }
    const auto length = group_mark(text, at, other);
    if (length == 0) break;
    if (group == 0 || group > 3 || (grouped && group != 3)) return std::nullopt;
    grouped = true;
    group = 0;
    at += length;
  }
  if (grouped && group != 3) return std::nullopt;
  std::size_t fraction = 0;
  if (at < text.size() && text[at] == mark) {
    normal += '.';
    ++at;
    while (at < text.size() && digit(text[at])) {
      normal += text[at];
      ++fraction;
      ++at;
    }
  }
  if (digits + fraction == 0) return std::nullopt;
  if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
    normal += 'e';
    ++at;
    if (at < text.size() && (text[at] == '-' || text[at] == '+')) normal += text[at++];
    std::size_t exponent = 0;
    while (at < text.size() && digit(text[at])) {
      normal += text[at];
      ++exponent;
      ++at;
    }
    if (exponent == 0) return std::nullopt;
  }
  if (at != text.size()) return std::nullopt;
  double value = 0;
  const auto parsed = std::from_chars(normal.data(), normal.data() + normal.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != normal.data() + normal.size() || !std::isfinite(value)) return std::nullopt;
  return percent ? value / 100.0 : value;
}

std::optional<bool> parse_data_switch(std::string_view cell, DataDecimal decimal) noexcept {
  const auto text = trim(cell);
  for (const auto word : {"true", "yes", "on"})
    if (equal_folded(text, word)) return true;
  for (const auto word : {"false", "no", "off"})
    if (equal_folded(text, word)) return false;
  if (const auto number = parse_data_number(text, decimal)) return *number != 0.0;
  return std::nullopt;
}

std::optional<Color> parse_data_color(std::string_view cell) noexcept {
  const auto text = trim(cell);
  if (text.empty()) return std::nullopt;
  if (text.front() == '#') return parse_hex(text.substr(1));
  if (text.find('(') != std::string_view::npos) return parse_rgb_function(text);
  if (text.size() > 20) return std::nullopt;
  std::string lower(text);
  for (auto& c : lower) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  const auto found = std::ranges::lower_bound(kCssColors, std::string_view(lower), {}, &NamedColor::name);
  if (found == kCssColors.end() || found->name != lower) return std::nullopt;
  const auto rgb = found->rgb;
  return Color{static_cast<int>((rgb >> 16) & 0xFF), static_cast<int>((rgb >> 8) & 0xFF), static_cast<int>(rgb & 0xFF), 255};
}

std::optional<std::size_t> parse_data_choice(std::string_view cell, std::span<const DataChoice> choices,
                                             DataDecimal decimal) noexcept {
  const auto text = trim(cell);
  if (text.empty()) return std::nullopt;
  for (std::size_t at = 0; at < choices.size(); ++at)
    if (equal_folded(text, choices[at].shown) || equal_folded(text, choices[at].saved)) return at;
  const auto number = parse_data_number(text, decimal);
  if (!number || *number < 0 || *number != std::floor(*number) || *number >= static_cast<double>(choices.size()))
    return std::nullopt;
  return static_cast<std::size_t>(*number);
}

DataCellRead read_data_cell(const DataTable& table, std::size_t column, double row, bool interpolate, DataDecimal decimal,
                            bool factorize) {
  DataCellRead read;
  if (!std::isfinite(row) || row < 0 || column >= table.column_count()) return read;
  const auto lower = static_cast<std::size_t>(std::floor(row));
  if (lower >= table.row_count()) return read;
  read.exists = true;
  read.text = std::string(table.cell(lower, column));
  const auto number_at = [&](std::size_t at) -> std::optional<double> {
    if (factorize) {
      const auto factor = table.factor(column, at);
      return factor ? std::optional<double>(static_cast<double>(*factor)) : std::nullopt;
    }
    return parse_data_number(table.cell(at, column), decimal);
  };
  read.number = number_at(lower);
  read.boolean = parse_data_switch(read.text, decimal);
  read.color = parse_data_color(read.text);
  const double t = row - static_cast<double>(lower);
  if (!interpolate || t <= 0 || lower + 1 >= table.row_count()) return read;
  if (read.number)
    if (const auto upper = number_at(lower + 1)) read.number = *read.number + (*upper - *read.number) * t;
  if (read.color)
    if (const auto upper = parse_data_color(table.cell(lower + 1, column))) read.color = blend(*read.color, *upper, t);
  return read;
}

DataCellRead read_data_path(const DataTable& table, std::string_view path) {
  DataCellRead read;
  const auto* json = table.json();
  // An empty path is an unfinished setting, not the whole document.
  const auto node = json && !path.empty() ? json->find(path) : std::nullopt;
  if (!node) return read;
  read.exists = true;
  read.text = json->text(*node);
  read.number = parse_data_number(read.text, DataDecimal::point);
  read.boolean = parse_data_switch(read.text, DataDecimal::point);
  read.color = parse_data_color(read.text);
  return read;
}

}  // namespace vecto::core
