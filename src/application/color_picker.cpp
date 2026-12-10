#include "vecto/application/color_picker.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/color_animation.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <numbers>
#include <regex>
#include <sstream>
#include <vector>

namespace vecto::application {
namespace {
constexpr double kEpsilon = 1.0e-12;

double clamp01(double value) noexcept { return std::clamp(value, 0.0, 1.0); }
double wrap_degrees(double value) noexcept {
  if (!std::isfinite(value)) return 0.0;
  value = std::fmod(value, 360.0);
  return value < 0.0 ? value + 360.0 : value;
}

struct Rgb final { double red{}, green{}, blue{}; };

// Graphical models edit normalized encoded RGB in the gamut's own primaries.
Rgb normalized(core::Color color, core::ColorProfile gamut) noexcept {
  color = core::color_in_space(color, core::profile_color_space(gamut, false));
  return {color.red, color.green, color.blue};
}
core::Color rgba(Rgb rgb, double alpha, core::ColorProfile gamut) noexcept {
  return {rgb.red, rgb.green, rgb.blue, clamp01(alpha), core::profile_color_space(gamut, false)};
}

std::array<double, 3> hsv_from_rgb(Rgb rgb) noexcept {
  const double maximum = std::max({rgb.red, rgb.green, rgb.blue});
  const double minimum = std::min({rgb.red, rgb.green, rgb.blue});
  const double delta = maximum - minimum;
  double hue{};
  if (delta > kEpsilon) {
    if (maximum == rgb.red) hue = 60.0 * std::fmod((rgb.green - rgb.blue) / delta, 6.0);
    else if (maximum == rgb.green) hue = 60.0 * ((rgb.blue - rgb.red) / delta + 2.0);
    else hue = 60.0 * ((rgb.red - rgb.green) / delta + 4.0);
  }
  return {wrap_degrees(hue), maximum <= kEpsilon ? 0.0 : delta / maximum, maximum};
}

Rgb rgb_from_hsv(double hue, double saturation, double value) noexcept {
  hue = wrap_degrees(hue);
  saturation = clamp01(saturation); value = clamp01(value);
  const double chroma = value * saturation;
  const double x = chroma * (1.0 - std::abs(std::fmod(hue / 60.0, 2.0) - 1.0));
  const double m = value - chroma;
  Rgb result;
  if (hue < 60.0) result = {chroma, x, 0.0};
  else if (hue < 120.0) result = {x, chroma, 0.0};
  else if (hue < 180.0) result = {0.0, chroma, x};
  else if (hue < 240.0) result = {0.0, x, chroma};
  else if (hue < 300.0) result = {x, 0.0, chroma};
  else result = {chroma, 0.0, x};
  result.red += m; result.green += m; result.blue += m;
  return result;
}

std::array<double, 3> hsl_from_rgb(Rgb rgb) noexcept {
  const double maximum = std::max({rgb.red, rgb.green, rgb.blue});
  const double minimum = std::min({rgb.red, rgb.green, rgb.blue});
  const double delta = maximum - minimum;
  const double lightness = (maximum + minimum) * 0.5;
  const auto hsv = hsv_from_rgb(rgb);
  const double saturation = delta <= kEpsilon ? 0.0
      : delta / (1.0 - std::abs(2.0 * lightness - 1.0));
  return {hsv[0], saturation, lightness};
}

Rgb rgb_from_hsl(double hue, double saturation, double lightness) noexcept {
  hue = wrap_degrees(hue); saturation = clamp01(saturation); lightness = clamp01(lightness);
  const double chroma = (1.0 - std::abs(2.0 * lightness - 1.0)) * saturation;
  const double value = lightness + chroma * 0.5;
  return rgb_from_hsv(hue, value <= kEpsilon ? 0.0 : chroma / value, value);
}

std::string number(double value, int precision = 1) {
  std::ostringstream stream;
  stream << std::fixed << std::setprecision(precision) << value;
  auto result = stream.str();
  while (precision > 0 && result.size() > 1 && result.back() == '0') {
    result.pop_back();
  }
  if (!result.empty() && result.back() == '.') result.pop_back();
  return result;
}

std::string lowercase(std::string value) {
  std::ranges::transform(value, value.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

std::vector<std::string> color_arguments(std::string body) {
  for (char& character : body) {
    if (character == ',' || character == '/') character = ' ';
  }
  std::istringstream stream(body);
  std::vector<std::string> result;
  for (std::string token; stream >> token;) result.push_back(std::move(token));
  return result;
}

std::optional<double> numeric_token(std::string token, bool* percentage = nullptr) {
  if (percentage) *percentage = false;
  if (!token.empty() && token.back() == '%') {
    if (percentage) *percentage = true;
    token.pop_back();
  }
  try {
    std::size_t used{};
    const double value = std::stod(token, &used);
    if (used != token.size() || !std::isfinite(value)) return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<double> hue_token(std::string token) {
  token = lowercase(std::move(token));
  double multiplier = 1.0;
  if (token.ends_with("deg")) token.resize(token.size() - 3);
  else if (token.ends_with("turn")) { token.resize(token.size() - 4); multiplier = 360.0; }
  else if (token.ends_with("rad")) {
    token.resize(token.size() - 3); multiplier = 180.0 / std::numbers::pi;
  }
  const auto value = numeric_token(std::move(token));
  return value ? std::optional<double>{*value * multiplier} : std::nullopt;
}

std::optional<double> alpha_token(const std::string& token) {
  bool percentage{};
  const auto value = numeric_token(token, &percentage);
  if (!value) return std::nullopt;
  if (percentage) return clamp01(*value / 100.0);
  return clamp01(*value > 1.0 ? *value / 255.0 : *value);
}

std::optional<core::Color> expanded_hex(std::string digits) {
  if (digits.size() == 3 || digits.size() == 4) {
    std::string expanded;
    expanded.reserve(digits.size() * 2);
    for (char digit : digits) { expanded.push_back(digit); expanded.push_back(digit); }
    digits = std::move(expanded);
  }
  return core::parse_color_hex('#' + digits);
}
}  // namespace

ColorChannels color_channels(core::Color color, ColorModel model,
                             core::ColorProfile gamut) noexcept {
  if (model == ColorModel::lab) {
    const auto lab = core::color_in_space(color, core::ColorSpace::cie_lab_d50);
    return {{lab.red, lab.green, lab.blue}, color.alpha};
  }
  if (model == ColorModel::cmyk) {
    const auto ink = core::color_in_space(color, core::ColorSpace::cmyk);
    return {{ink.red * 100.0, ink.green * 100.0, ink.blue * 100.0}, color.alpha, ink.black * 100.0};
  }
  const auto rgb = normalized(color, gamut);
  ColorChannels output;
  output.alpha = color.alpha;
  switch (model) {
    case ColorModel::lab: case ColorModel::cmyk: break; // Handled above.
    case ColorModel::oklch: {
      const auto value = core::animation_oklch(color);
      output.values = {value.lightness * 100.0, value.chroma, value.hue};
      break;
    }
    case ColorModel::hwb: {
      const auto hsv = hsv_from_rgb(rgb);
      output.values = {hsv[0], std::min({rgb.red, rgb.green, rgb.blue}) * 100.0,
                       (1.0 - std::max({rgb.red, rgb.green, rgb.blue})) * 100.0};
      break;
    }
    case ColorModel::hsl: {
      const auto value = hsl_from_rgb(rgb);
      output.values = {value[0], value[1] * 100.0, value[2] * 100.0};
      break;
    }
    case ColorModel::hsv: {
      const auto value = hsv_from_rgb(rgb);
      output.values = {value[0], value[1] * 100.0, value[2] * 100.0};
      break;
    }
    case ColorModel::rgb:
      output.values = {rgb.red * 255.0, rgb.green * 255.0, rgb.blue * 255.0};
      break;
  }
  return output;
}

core::Color color_from_channels(ColorChannels channels, ColorModel model,
                                core::ColorProfile gamut) noexcept {
  if (model == ColorModel::lab)
    return {std::max(0.0, channels.values[0]), channels.values[1], channels.values[2],
            clamp01(channels.alpha), core::ColorSpace::cie_lab_d50};
  if (model == ColorModel::cmyk)
    return core::cmyk_color(clamp01(channels.values[0] / 100.0), clamp01(channels.values[1] / 100.0),
                            clamp01(channels.values[2] / 100.0), clamp01(channels.black / 100.0),
                            clamp01(channels.alpha));
  Rgb rgb;
  switch (model) {
    case ColorModel::lab: case ColorModel::cmyk: break; // Handled above without RGB.
    case ColorModel::oklch:
      return core::color_in_space(core::animation_rgb({channels.values[0] / 100.0,
          std::max(0.0, channels.values[1]), channels.values[2], clamp01(channels.alpha)}),
          core::profile_color_space(gamut, false));
    case ColorModel::hwb: {
      double white = clamp01(channels.values[1] / 100.0);
      double black = clamp01(channels.values[2] / 100.0);
      if (white + black >= 1.0) {
        const double gray = white / std::max(kEpsilon, white + black);
        rgb = {gray, gray, gray};
      } else {
        rgb = rgb_from_hsv(channels.values[0], 1.0, 1.0);
        const double scale = 1.0 - white - black;
        rgb = {rgb.red * scale + white, rgb.green * scale + white,
               rgb.blue * scale + white};
      }
      break;
    }
    case ColorModel::hsl:
      rgb = rgb_from_hsl(channels.values[0], channels.values[1] / 100.0,
                         channels.values[2] / 100.0);
      break;
    case ColorModel::hsv:
      rgb = rgb_from_hsv(channels.values[0], channels.values[1] / 100.0,
                         channels.values[2] / 100.0);
      break;
    case ColorModel::rgb:
      rgb = {channels.values[0] / 255.0, channels.values[1] / 255.0,
             channels.values[2] / 255.0};
      break;
  }
  return rgba(rgb, channels.alpha, gamut);
}

GamutFit color_gamut_fit(core::Color color, core::ColorProfile profile) noexcept {
  // Tolerates conversion round-off, well below one 16-bit code value.
  constexpr double tolerance = 1e-5;
  color = core::color_in_space(color, core::profile_color_space(profile, false));
  const std::array components{color.red, color.green, color.blue};
  if (std::ranges::any_of(components, [](double value) { return value < -tolerance; }))
    return GamutFit::outside;
  return std::ranges::any_of(components, [](double value) { return value > 1.0 + tolerance; })
      ? GamutFit::above_range : GamutFit::inside;
}

std::string color_model_css(core::Color color, ColorModel model) {
  const auto value = color_channels(color, model);
  const auto alpha = number(value.alpha, 3);
  switch (model) {
    case ColorModel::oklch:
      return "oklch(" + number(value.values[0]) + "% " + number(value.values[1], 3) +
          " " + number(value.values[2]) + " / " + alpha + ")";
    case ColorModel::hwb:
      return "hwb(" + number(value.values[0]) + " " + number(value.values[1]) + "% " +
          number(value.values[2]) + "% / " + alpha + ")";
    case ColorModel::hsl:
      return "hsl(" + number(value.values[0]) + " " + number(value.values[1]) + "% " +
          number(value.values[2]) + "% / " + alpha + ")";
    case ColorModel::hsv:
      return "hsv(" + number(value.values[0]) + " " + number(value.values[1]) + "% " +
          number(value.values[2]) + "% / " + alpha + ")";
    case ColorModel::rgb:
      return "rgb(" + number(value.values[0], 0) + " " + number(value.values[1], 0) +
          " " + number(value.values[2], 0) + " / " + alpha + ")";
    case ColorModel::lab:
      return "lab(" + number(value.values[0], 2) + " " + number(value.values[1], 2) + " " +
          number(value.values[2], 2) + " / " + alpha + ")";
    case ColorModel::cmyk:  // CSS Color 5 device-cmyk(), ink in percent.
      return "device-cmyk(" + number(value.values[0], 2) + "% " + number(value.values[1], 2) + "% " +
          number(value.values[2], 2) + "% " + number(value.black, 2) + "% / " + alpha + ")";
  }
  return {};
}

std::string color_rgba_string(core::Color color) {
  color = core::color_in_space(color, core::ColorSpace::srgb);
  const auto precise = [](double value) {
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return std::string(buffer.data(), result.ptr);
  };
  return "rgba(" + precise(color.red * 255.0) + ", " + precise(color.green * 255.0) +
      ", " + precise(color.blue * 255.0) + ", " + precise(color.alpha) + ")";
}

std::optional<core::Color> parse_color_string(std::string_view text) noexcept {
  try {
    const std::string source(text);
    std::smatch match;
    const std::regex exact_hex(
        R"(^\s*#?([0-9a-f]{8}|[0-9a-f]{6}|[0-9a-f]{4}|[0-9a-f]{3})\s*$)",
        std::regex::icase);
    const std::regex embedded_hex(
        R"(#([0-9a-f]{8}|[0-9a-f]{6}|[0-9a-f]{4}|[0-9a-f]{3})(?![0-9a-f]))",
        std::regex::icase);
    if (std::regex_match(source, match, exact_hex) ||
        std::regex_search(source, match, embedded_hex)) {
      return expanded_hex(match[1].str());
    }

    const std::regex function(
        R"(\b(device-cmyk|oklch|lab|hwb|hsla?|hsva?|rgba?)\s*\(([^)]*)\))", std::regex::icase);
    if (!std::regex_search(source, match, function)) return std::nullopt;
    const std::string name = lowercase(match[1].str());
    const auto arguments = color_arguments(match[2].str());
    if (name == "device-cmyk") {
      // Ink as a number in [0, 1] or a percentage; optional alpha.
      if (arguments.size() != 4 && arguments.size() != 5) return std::nullopt;
      ColorChannels ink;
      for (std::size_t index = 0; index < 4; ++index) {
        bool percentage{};
        const auto value = numeric_token(arguments[index], &percentage);
        if (!value) return std::nullopt;
        (index < 3 ? ink.values[index] : ink.black) = std::clamp(percentage ? *value : *value * 100.0, 0.0, 100.0);
      }
      ink.alpha = arguments.size() == 5 ? alpha_token(arguments[4]).value_or(-1.0) : 1.0;
      if (ink.alpha < 0.0) return std::nullopt;
      return color_from_channels(ink, ColorModel::cmyk);
    }
    if (arguments.size() != 3 && arguments.size() != 4) return std::nullopt;
    const double alpha = arguments.size() == 4
        ? alpha_token(arguments[3]).value_or(-1.0) : 1.0;
    if (alpha < 0.0) return std::nullopt;

    if (name == "rgb" || name == "rgba") {
      std::array<double, 3> components{};
      for (std::size_t index = 0; index < components.size(); ++index) {
        bool percentage{};
        const auto value = numeric_token(arguments[index], &percentage);
        if (!value) return std::nullopt;
        components[index] = percentage ? clamp01(*value / 100.0) * 255.0
                                       : std::clamp(*value, 0.0, 255.0);
      }
      return color_from_channels({components, alpha}, ColorModel::rgb);
    }
    if (name == "lab") {
      // CSS Color 4: L* 100% = 100 and a*/b* 100% = 125, relative to D50.
      std::array<double, 3> components{};
      for (std::size_t index = 0; index < components.size(); ++index) {
        bool percentage{};
        const auto value = numeric_token(arguments[index], &percentage);
        if (!value) return std::nullopt;
        components[index] = percentage && index > 0 ? *value * 1.25 : *value;
      }
      return color_from_channels({components, alpha}, ColorModel::lab);
    }

    const auto hue = name == "oklch" ? numeric_token(arguments[2])
                                      : hue_token(arguments[0]);
    if (!hue) return std::nullopt;
    if (name == "oklch") {
      bool lightness_percent{};
      const auto lightness = numeric_token(arguments[0], &lightness_percent);
      const auto chroma = numeric_token(arguments[1]);
      if (!lightness || !chroma) return std::nullopt;
      const double displayed_lightness = lightness_percent ? *lightness : *lightness * 100.0;
      return color_from_channels({{std::clamp(displayed_lightness, 0.0, 100.0), *chroma, *hue}, alpha},
                                 ColorModel::oklch);
    }
    bool second_percent{}, third_percent{};
    const auto second = numeric_token(arguments[1], &second_percent);
    const auto third = numeric_token(arguments[2], &third_percent);
    if (!second || !third) return std::nullopt;
    const double second_value = second_percent ? *second : *second;
    const double third_value = third_percent ? *third : *third;
    const ColorModel model = name == "hwb" ? ColorModel::hwb
        : (name == "hsl" || name == "hsla") ? ColorModel::hsl : ColorModel::hsv;
    return color_from_channels({{*hue, second_value, third_value}, alpha}, model);
  } catch (...) {
    return std::nullopt;
  }
}

std::string_view color_model_name(ColorModel model) noexcept {
  switch (model) {
    case ColorModel::oklch: return "OKLCH";
    case ColorModel::hwb: return "HWB";
    case ColorModel::hsl: return "HSL";
    case ColorModel::hsv: return "HSV";
    case ColorModel::rgb: return "RGB";
    case ColorModel::lab: return "Lab";
    case ColorModel::cmyk: return "CMYK";
  }
  return "RGB";
}

core::Color with_sampled_rgb(core::Color original, core::Color sampled) noexcept {
  sampled.alpha = original.alpha;
  return sampled;
}

}  // namespace vecto::application
