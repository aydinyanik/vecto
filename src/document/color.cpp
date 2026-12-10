#include "vecto/core/color.hpp"
#include <array>
#include <span>
#include <charconv>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::string_view kLabToken{"cie-lab-d50"}, kCmykToken{"cmyk"};
std::string color_space_token(ColorSpace space) {
  if (color_space_lab(space)) return std::string(kLabToken);
  if (color_space_cmyk(space)) return std::string(kCmykToken);
  const std::string profile(color_profile_name(color_space_profile(space)));
  return color_space_linear(space) ? "linear-" + profile : profile;
}
}  // namespace
// CMYK writes C M Y K alpha; every other encoding writes three components and alpha.
std::string color_serialized(Color c) {
  if (!valid_color(c)) throw std::invalid_argument("Invalid authored color");
  if (color_space_ink(c.space)) {
    // Named ink: "ink <ink id> <tint> <alpha>".
    std::string result = "ink " + c.ink.text();
    for (const double v : {c.red, c.alpha}) {
      std::array<char, 64> buffer{};
      const auto encoded = std::to_chars(buffer.data(), buffer.data() + buffer.size(), v);
      result += ' ';
      result.append(buffer.data(), encoded.ptr);
    }
    return result;
  }
  std::string result = color_space_token(c.space);
  const bool cmyk = color_space_cmyk(c.space);
  const std::array values{c.red, c.green, c.blue, cmyk ? c.black : c.alpha, c.alpha};
  for (const double v : std::span(values).first(cmyk ? 5 : 4)) {
    std::array<char, 64> buffer{};
    const auto encoded = std::to_chars(buffer.data(), buffer.data() + buffer.size(), v);
    result += ' ';
    result.append(buffer.data(), encoded.ptr);
  }
  return result;
}
std::optional<Color> parse_color_serialized(std::string_view text) noexcept {
  Color c;
  const auto separator = text.find(' ');
  if (separator == std::string_view::npos) return {};
  const auto token = text.substr(0, separator);
  if (token == "ink") {
    text.remove_prefix(separator + 1);
    const auto id_end = text.find(' ');
    if (id_end == std::string_view::npos || !is_uuid_v7(text.substr(0, id_end))) return {};
    c = ink_color(Uuid(text.substr(0, id_end)), 0);
    text.remove_prefix(id_end + 1);
    for (double* v : {&c.red, &c.alpha}) {
      const auto parsed = std::from_chars(text.data(), text.data() + text.size(), *v);
      if (parsed.ec != std::errc{}) return {};
      text.remove_prefix(static_cast<std::size_t>(parsed.ptr - text.data()));
      if (v == &c.red) {
        if (!text.starts_with(' ')) return {};
        text.remove_prefix(1);
      }
    }
    return text.empty() && valid_color(c) ? std::optional{c} : std::nullopt;
  }
  const bool lab = token == kLabToken, cmyk = token == kCmykToken;
  const bool linear = token.starts_with("linear-");
  const auto profile = parse_color_profile(linear ? token.substr(7) : token);
  if (!profile && !lab && !cmyk) return {};
  c.space = lab ? ColorSpace::cie_lab_d50 : cmyk ? ColorSpace::cmyk : profile_color_space(*profile, linear);
  text.remove_prefix(separator + 1);
  const std::array fields{&c.red, &c.green, &c.blue, cmyk ? &c.black : &c.alpha, &c.alpha};
  for (double* v : std::span(fields).first(cmyk ? 5 : 4)) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), *v);
    if (parsed.ec != std::errc{}) return {};
    text.remove_prefix(static_cast<std::size_t>(parsed.ptr - text.data()));
    if (v != &c.alpha) {
      if (!text.starts_with(' ')) return {};
      text.remove_prefix(1);
    }
  }
  return text.empty() && valid_color(c) ? std::optional{c} : std::nullopt;
}
}  // namespace vecto::core
