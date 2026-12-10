#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "vecto/core/document_value_types.hpp"

namespace vecto::core {
// Named encodings: each RGB one pairs a built-in profile's D65 primaries with
// either its encoded transfer function or linear light. cie_lab_d50 is CIELAB
// relative to the ICC D50 white; its red/green/blue members hold L*, a* and b*.
// cmyk is process ink in the document CMYK profile (ICC-008): red/green/blue hold
// C, M, Y and `black` holds K, all ink fractions in [0, 1]. ink is a named ink
// (the Spot swatch `ink`) at a tint in red [0, 1]; its appearance comes from the
// swatch's alternate color through the installed ink table (pdf-export.md 4.2).
// Enumerator order is persisted only by name; srgb/linear_srgb keep their values.
enum class ColorSpace : std::uint8_t {
  srgb, linear_srgb, adobe_rgb, linear_adobe_rgb, display_p3, linear_display_p3, cie_lab_d50, cmyk, ink
};
// Built-in document editing profiles. Adobe RGB is "(1998)-compatible": Vecto
// generates the definition from the published primaries and 563/256 gamma.
enum class ColorProfile : std::uint8_t { srgb, adobe_rgb, display_p3 };
inline constexpr std::array kColorProfiles{
    ColorProfile::srgb, ColorProfile::adobe_rgb, ColorProfile::display_p3};

// Straight floating RGB; alpha is coverage. Integer palette literals are an
// explicit sRGB byte input convenience, never the representation of stored color.
struct ColorValueIntent final {
  double red{}, green{}, blue{}, alpha{1.0};
  ColorSpace space{ColorSpace::srgb};
  double black{};  // K ink of a cmyk color; zero for every other encoding.
  Uuid ink{};      // Named ink identity of an ink color; empty for every other encoding.
  constexpr ColorValueIntent() = default;
  constexpr ColorValueIntent(double r, double g, double b, double a,
                             ColorSpace encoding = ColorSpace::srgb)
      : red(r), green(g), blue(b), alpha(a), space(encoding) {}
  template<std::integral R, std::integral G, std::integral B, std::integral A>
  constexpr ColorValueIntent(R r, G g, B b, A a)
      : red(r / 255.0), green(g / 255.0), blue(b / 255.0), alpha(a / 255.0) {}
  friend bool operator==(const ColorValueIntent&, const ColorValueIntent&) = default;
};
using Color = ColorValueIntent;

[[nodiscard]] constexpr Color cmyk_color(double cyan, double magenta, double yellow, double black,
                                         double alpha = 1.0) noexcept {
  Color color{cyan, magenta, yellow, alpha, ColorSpace::cmyk};
  color.black = black;
  return color;
}

// Lab and CMYK are not RGB profile encodings; color_space_profile reports sRGB for
// them, so RGB consumers must convert through color_in_space, never read members.
[[nodiscard]] constexpr bool color_space_lab(ColorSpace space) noexcept {
  return space == ColorSpace::cie_lab_d50;
}
[[nodiscard]] constexpr bool color_space_cmyk(ColorSpace space) noexcept {
  return space == ColorSpace::cmyk;
}
[[nodiscard]] constexpr bool color_space_ink(ColorSpace space) noexcept {
  return space == ColorSpace::ink;
}
// Encodings whose members are not RGB components (Lab axes, ink amounts, tints).
[[nodiscard]] constexpr bool color_space_non_rgb(ColorSpace space) noexcept {
  return color_space_lab(space) || color_space_cmyk(space) || color_space_ink(space);
}
// A named ink at `tint` (100% = 1); appearance follows the ink's alternate.
[[nodiscard]] inline Color ink_color(Uuid ink, double tint, double alpha = 1.0) noexcept {
  Color color{tint, 0.0, 0.0, alpha, ColorSpace::ink};
  color.ink = ink;
  return color;
}
[[nodiscard]] constexpr ColorProfile color_space_profile(ColorSpace space) noexcept {
  switch (space) {
    case ColorSpace::adobe_rgb: case ColorSpace::linear_adobe_rgb: return ColorProfile::adobe_rgb;
    case ColorSpace::display_p3: case ColorSpace::linear_display_p3: return ColorProfile::display_p3;
    default: return ColorProfile::srgb;
  }
}
[[nodiscard]] constexpr bool color_space_linear(ColorSpace space) noexcept {
  return space == ColorSpace::linear_srgb || space == ColorSpace::linear_adobe_rgb ||
      space == ColorSpace::linear_display_p3;
}
[[nodiscard]] constexpr ColorSpace profile_color_space(ColorProfile profile, bool linear) noexcept {
  switch (profile) {
    case ColorProfile::adobe_rgb: return linear ? ColorSpace::linear_adobe_rgb : ColorSpace::adobe_rgb;
    case ColorProfile::display_p3: return linear ? ColorSpace::linear_display_p3 : ColorSpace::display_p3;
    case ColorProfile::srgb: break;
  }
  return linear ? ColorSpace::linear_srgb : ColorSpace::srgb;
}
// Persisted identifiers; presentation labels live in color_profile_label.
[[nodiscard]] constexpr std::string_view color_profile_name(ColorProfile profile) noexcept {
  switch (profile) {
    case ColorProfile::adobe_rgb: return "adobe-rgb-1998";
    case ColorProfile::display_p3: return "display-p3";
    case ColorProfile::srgb: break;
  }
  return "srgb";
}
[[nodiscard]] constexpr std::string_view color_profile_label(ColorProfile profile) noexcept {
  switch (profile) {
    case ColorProfile::adobe_rgb: return "Adobe RGB (1998) compatible";
    case ColorProfile::display_p3: return "Display P3";
    case ColorProfile::srgb: break;
  }
  return "sRGB IEC61966-2.1";
}
[[nodiscard]] constexpr std::optional<ColorProfile> parse_color_profile(std::string_view name) noexcept {
  for (const auto profile : kColorProfiles)
    if (color_profile_name(profile) == name) return profile;
  return std::nullopt;
}

struct DocumentColorIntent final {
  std::string_view policy{"linear-rgb-v1"};
  std::string_view working_space{"linear-srgb"};
  // Document editing profile: interpretation of new colors and editing controls.
  std::string_view authored_space{"srgb"};
  std::string_view config{"vecto-srgb-v1"};
  std::string_view config_sha256{"3e7345604642c2b84a7616d4ee7d08074ab611867417094db096dd818d618fd8"};
  friend bool operator==(const DocumentColorIntent&, const DocumentColorIntent&) = default;
};

[[nodiscard]] inline bool valid_color(Color c) noexcept {
  if (!std::isfinite(c.red) || !std::isfinite(c.green) || !std::isfinite(c.blue) ||
      !std::isfinite(c.alpha) || c.alpha < 0 || c.alpha > 1 ||
      static_cast<std::uint8_t>(c.space) > static_cast<std::uint8_t>(ColorSpace::ink))
    return false;
  if (color_space_ink(c.space))
    return !c.ink.empty() && c.red >= 0 && c.red <= 1 && c.green == 0 && c.blue == 0 && c.black == 0;
  if (!c.ink.empty()) return false;
  if (!color_space_cmyk(c.space)) return c.black == 0;
  const auto ink = [](double v) { return v >= 0 && v <= 1; };
  return ink(c.red) && ink(c.green) && ink(c.blue) && ink(c.black);
}
// The bundled OCIO config uses the linear-negative extended sRGB transfer.
// Display P3 shares it.
[[nodiscard]] inline double srgb_to_working(double v) noexcept {
  return v <= 0.04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
}
[[nodiscard]] inline double working_to_srgb(double v) noexcept {
  return v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - .055;
}
// Adobe RGB (1998) is a pure 563/256 power law, extended by mirroring the sign.
inline constexpr double kAdobeRgbGamma = 563.0 / 256.0;
[[nodiscard]] inline double adobe_rgb_to_linear(double v) noexcept {
  return std::copysign(std::pow(std::abs(v), kAdobeRgbGamma), v);
}
[[nodiscard]] inline double linear_to_adobe_rgb(double v) noexcept {
  return std::copysign(std::pow(std::abs(v), 1.0 / kAdobeRgbGamma), v);
}

namespace color_math {
using ColorMatrix = std::array<double, 9>;
[[nodiscard]] constexpr ColorMatrix color_multiply(const ColorMatrix& a, const ColorMatrix& b) noexcept {
  ColorMatrix r{};
  for (int row = 0; row < 3; ++row)
    for (int column = 0; column < 3; ++column)
      for (int k = 0; k < 3; ++k) r[row * 3 + column] += a[row * 3 + k] * b[k * 3 + column];
  return r;
}
[[nodiscard]] constexpr ColorMatrix color_inverse(const ColorMatrix& m) noexcept {
  const double c0 = m[4] * m[8] - m[5] * m[7], c1 = m[5] * m[6] - m[3] * m[8],
               c2 = m[3] * m[7] - m[4] * m[6];
  const double d = m[0] * c0 + m[1] * c1 + m[2] * c2;
  return {c0 / d, (m[2] * m[7] - m[1] * m[8]) / d, (m[1] * m[5] - m[2] * m[4]) / d,
          c1 / d, (m[0] * m[8] - m[2] * m[6]) / d, (m[2] * m[3] - m[0] * m[5]) / d,
          c2 / d, (m[1] * m[6] - m[0] * m[7]) / d, (m[0] * m[4] - m[1] * m[3]) / d};
}
// Linear RGB to CIE XYZ from xy chromaticities and the shared D65 white.
[[nodiscard]] constexpr ColorMatrix rgb_to_xyz(double xr, double yr, double xg, double yg,
                                              double xb, double yb) noexcept {
  constexpr double xw = .3127, yw = .3290;
  const ColorMatrix primaries{xr / yr, xg / yg, xb / yb, 1, 1, 1,
                              (1 - xr - yr) / yr, (1 - xg - yg) / yg, (1 - xb - yb) / yb};
  const auto inverse = color_inverse(primaries);
  const double white[3]{xw / yw, 1, (1 - xw - yw) / yw};
  ColorMatrix scaled = primaries;
  for (int column = 0; column < 3; ++column) {
    const double s = inverse[column * 3] * white[0] + inverse[column * 3 + 1] * white[1] +
        inverse[column * 3 + 2] * white[2];
    for (int row = 0; row < 3; ++row) scaled[row * 3 + column] *= s;
  }
  return scaled;
}
inline constexpr auto kSrgbToXyz = rgb_to_xyz(.64, .33, .30, .60, .15, .06);
inline constexpr auto kAdobeRgbToXyz = rgb_to_xyz(.64, .33, .21, .71, .15, .06);
inline constexpr auto kDisplayP3ToXyz = rgb_to_xyz(.680, .320, .265, .690, .150, .060);
inline constexpr auto kXyzToSrgb = color_inverse(kSrgbToXyz);
// All profiles share D65, so no chromatic adaptation is involved.
inline constexpr std::array<ColorMatrix, 3> kProfileToLinearSrgb{
    ColorMatrix{1, 0, 0, 0, 1, 0, 0, 0, 1}, color_multiply(kXyzToSrgb, kAdobeRgbToXyz),
    color_multiply(kXyzToSrgb, kDisplayP3ToXyz)};
inline constexpr std::array<ColorMatrix, 3> kLinearSrgbToProfile{
    ColorMatrix{1, 0, 0, 0, 1, 0, 0, 0, 1},
    color_multiply(color_inverse(kAdobeRgbToXyz), kSrgbToXyz),
    color_multiply(color_inverse(kDisplayP3ToXyz), kSrgbToXyz)};

// ICC PCS (D50) white and the Bradford cone response; ICC.1 Annex E adapts the
// D65 profiles to it. CIELAB is defined relative to this white.
inline constexpr std::array<double, 3> kD50White{.9642, 1, .8249};
inline constexpr ColorMatrix kBradford{.8951, .2664, -.1614, -.7502, 1.7135, .0367, .0389, -.0685, 1.0296};
[[nodiscard]] constexpr ColorMatrix d65_to_d50() noexcept {
  constexpr double d65[3]{.3127 / .3290, 1, (1 - .3127 - .3290) / .3290};
  ColorMatrix scale{};
  for (int i = 0; i < 3; ++i) {
    const double from = kBradford[i * 3] * d65[0] + kBradford[i * 3 + 1] * d65[1] + kBradford[i * 3 + 2] * d65[2];
    const double to = kBradford[i * 3] * kD50White[0] + kBradford[i * 3 + 1] * kD50White[1] +
        kBradford[i * 3 + 2] * kD50White[2];
    scale[i * 4] = to / from;
  }
  return color_multiply(color_inverse(kBradford), color_multiply(scale, kBradford));
}
inline constexpr auto kLinearSrgbToXyzD50 = color_multiply(d65_to_d50(), kSrgbToXyz);
inline constexpr auto kXyzD50ToLinearSrgb = color_inverse(kLinearSrgbToXyzD50);

[[nodiscard]] inline double decode_transfer(ColorProfile profile, double v) noexcept {
  return profile == ColorProfile::adobe_rgb ? adobe_rgb_to_linear(v) : srgb_to_working(v);
}
[[nodiscard]] inline double encode_transfer(ColorProfile profile, double v) noexcept {
  return profile == ColorProfile::adobe_rgb ? linear_to_adobe_rgb(v) : working_to_srgb(v);
}
[[nodiscard]] inline Color apply_color_matrix(const ColorMatrix& m, Color c, ColorSpace space) noexcept {
  return {m[0] * c.red + m[1] * c.green + m[2] * c.blue,
          m[3] * c.red + m[4] * c.green + m[5] * c.blue,
          m[6] * c.red + m[7] * c.green + m[8] * c.blue, c.alpha, space};
}
// CIE 15 Lab with the exact 216/24389 and 24389/27 constants. The piecewise
// function is monotonic over all reals, so out-of-gamut values round-trip.
[[nodiscard]] inline Color linear_srgb_to_lab(Color c) noexcept {
  const auto xyz = apply_color_matrix(kLinearSrgbToXyzD50, c, ColorSpace::cie_lab_d50);
  const auto f = [](double t) {
    return t > 216.0 / 24389.0 ? std::cbrt(t) : (24389.0 / 27.0 * t + 16) / 116;
  };
  const double fx = f(xyz.red / kD50White[0]), fy = f(xyz.green), fz = f(xyz.blue / kD50White[2]);
  return {116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz), c.alpha, ColorSpace::cie_lab_d50};
}
[[nodiscard]] inline Color lab_to_linear_srgb(Color c) noexcept {
  const double fy = (c.red + 16) / 116, fx = fy + c.green / 500, fz = fy - c.blue / 200;
  const auto f_inverse = [](double t) {
    const double cube = t * t * t;
    return cube > 216.0 / 24389.0 ? cube : (116 * t - 16) * 27.0 / 24389.0;
  };
  return apply_color_matrix(kXyzD50ToLinearSrgb,
      {f_inverse(fx) * kD50White[0], f_inverse(fy), f_inverse(fz) * kD50White[2], c.alpha},
      ColorSpace::linear_srgb);
}
}  // namespace color_math

// ICC-008: converts document-CMYK ink to and from extended linear sRGB. The
// application implements it over the ICC adapter; implementations are immutable
// and safe to call concurrently. See cmyk_conversion.hpp for installation.
class CmykConverter {
 public:
  CmykConverter() noexcept : cache_identity_(next_identity_.fetch_add(1, std::memory_order_relaxed)) {}
  CmykConverter(const CmykConverter&) = delete;
  CmykConverter& operator=(const CmykConverter&) = delete;
  virtual ~CmykConverter() = default;
  // Derived pixels depend on this immutable transform, never a recyclable address.
  [[nodiscard]] std::uint64_t cache_identity() const noexcept { return cache_identity_; }
  [[nodiscard]] virtual Color to_linear_srgb(Color cmyk) const noexcept = 0;
  [[nodiscard]] virtual Color to_cmyk(Color linear_srgb) const noexcept = 0;

 private:
  inline static std::atomic<std::uint64_t> next_identity_{1};
  const std::uint64_t cache_identity_;
};
namespace detail {
// Installed by CmykConversionScope; null selects the uncalibrated fallback.
inline thread_local const CmykConverter* active_cmyk_converter{};
}  // namespace detail

// Full-tint alternates of the document's named inks (Spot swatches), by identity.
struct InkAlternate final {
  Uuid id;
  Color alternate;
  friend bool operator==(const InkAlternate&, const InkAlternate&) = default;
};
struct InkTable final {
  std::vector<InkAlternate> inks;
  [[nodiscard]] const Color* find(Uuid id) const noexcept {
    for (const auto& ink : inks) if (ink.id == id) return &ink.alternate;
    return nullptr;
  }
  friend bool operator==(const InkTable&, const InkTable&) = default;
};
namespace detail {
// Installed with the CMYK converter (CmykConversionScope); null resolves no ink.
inline thread_local const InkTable* active_ink_table{};
}  // namespace detail

[[nodiscard]] inline std::uint64_t cmyk_conversion_identity() noexcept {
  return detail::active_cmyk_converter ? detail::active_cmyk_converter->cache_identity() : 0;
}

namespace color_math {
// Uncalibrated device CMYK over encoded sRGB, used only without an installed
// converter (no document CMYK profile, or an unresolved one).
[[nodiscard]] inline Color uncalibrated_cmyk_to_linear_srgb(Color c) noexcept {
  const auto channel = [&c](double ink) { return srgb_to_working((1 - ink) * (1 - c.black)); };
  return {channel(c.red), channel(c.green), channel(c.blue), c.alpha, ColorSpace::linear_srgb};
}
[[nodiscard]] inline Color uncalibrated_linear_srgb_to_cmyk(Color c) noexcept {
  const auto encoded = [](double v) { return std::clamp(working_to_srgb(v), 0.0, 1.0); };
  const double r = encoded(c.red), g = encoded(c.green), b = encoded(c.blue);
  const double k = 1 - std::max({r, g, b});
  const auto ink = [k](double v) { return k >= 1 ? 0.0 : std::clamp((1 - v - k) / (1 - k), 0.0, 1.0); };
  return cmyk_color(ink(r), ink(g), ink(b), k, c.alpha);
}
[[nodiscard]] inline Color cmyk_to_linear_srgb(Color c) noexcept {
  auto result = detail::active_cmyk_converter ? detail::active_cmyk_converter->to_linear_srgb(c)
                                              : uncalibrated_cmyk_to_linear_srgb(c);
  result.space = ColorSpace::linear_srgb; result.black = 0; result.alpha = c.alpha;
  return result;
}
[[nodiscard]] inline Color linear_srgb_to_cmyk(Color c) noexcept {
  auto result = detail::active_cmyk_converter ? detail::active_cmyk_converter->to_cmyk(c)
                                              : uncalibrated_linear_srgb_to_cmyk(c);
  result.space = ColorSpace::cmyk; result.alpha = c.alpha;
  return result;
}
}  // namespace color_math

[[nodiscard]] inline Color color_in_space(Color c, ColorSpace space) noexcept;
namespace color_math {
// Appearance of an ink color: its alternate at the tint (tint transform), still
// in the alternate's encoding. An unresolved ink appears as a black tint.
[[nodiscard]] inline Color ink_appearance(Color c) noexcept {
  const auto* table = detail::active_ink_table;
  const Color* alternate = table ? table->find(c.ink) : nullptr;
  const double t = std::clamp(c.red, 0.0, 1.0);
  if (!alternate || color_space_ink(alternate->space)) return cmyk_color(0, 0, 0, t, c.alpha);
  const auto& a = *alternate;
  if (t == 1.0) {  // Full tint is the alternate itself, in its own encoding.
    auto full = a;
    full.alpha = c.alpha;
    return full;
  }
  if (color_space_cmyk(a.space)) return cmyk_color(t * a.red, t * a.green, t * a.blue, t * a.black, c.alpha);
  if (color_space_lab(a.space))
    return {100.0 + t * (a.red - 100.0), t * a.green, t * a.blue, c.alpha, ColorSpace::cie_lab_d50};
  // RGB alternates tint from paper white in linear light.
  const auto linear = color_in_space(a, ColorSpace::linear_srgb);
  const auto mix = [t](double v) { return 1.0 + t * (v - 1.0); };
  return {mix(linear.red), mix(linear.green), mix(linear.blue), c.alpha, ColorSpace::linear_srgb};
}
}  // namespace color_math
// Context identity of a color's appearance: CMYK depends on the installed
// converter, an ink also on its alternate. Zero for self-contained encodings.
[[nodiscard]] inline std::uint64_t color_context_identity(Color c) noexcept {
  if (color_space_cmyk(c.space)) return cmyk_conversion_identity();
  if (!color_space_ink(c.space)) return 0;
  const auto alternate = color_math::ink_appearance(ink_color(c.ink, 1.0));
  std::uint64_t hash = 1469598103934665603ULL ^ c.ink.handle();
  for (double v : {alternate.red, alternate.green, alternate.blue, alternate.black,
                   static_cast<double>(alternate.space)}) {
    hash = (hash ^ std::bit_cast<std::uint64_t>(v)) * 1099511628211ULL;
  }
  return hash ^ cmyk_conversion_identity();
}

// Unclamped conversion between named encodings. Same-primaries conversions only
// change the transfer function; others pass through extended linear sRGB, so
// out-of-gamut colors survive as negative or above-one components.
[[nodiscard]] inline Color color_in_space(Color c, ColorSpace space) noexcept {
  if (c.space == space) return c;
  // Named inks leave through their alternate; nothing converts into an ink.
  if (color_space_ink(c.space)) return color_in_space(color_math::ink_appearance(c), space);
  if (color_space_ink(space)) return c;
  // CMYK leaves ink through the installed converter; ink results are clipped to [0, 1].
  if (color_space_cmyk(c.space)) return color_in_space(color_math::cmyk_to_linear_srgb(c), space);
  if (color_space_cmyk(space))
    return color_math::linear_srgb_to_cmyk(color_in_space(c, ColorSpace::linear_srgb));
  if (color_space_lab(c.space)) return color_in_space(color_math::lab_to_linear_srgb(c), space);
  if (color_space_lab(space))
    return color_math::linear_srgb_to_lab(color_in_space(c, ColorSpace::linear_srgb));
  const auto from = color_space_profile(c.space), to = color_space_profile(space);
  const auto transfer = [](Color value, auto convert, ColorSpace target) {
    return Color{convert(value.red), convert(value.green), convert(value.blue), value.alpha, target};
  };
  const auto decode = [&](Color value, ColorProfile profile, ColorSpace target) {
    return transfer(value, [profile](double v) { return color_math::decode_transfer(profile, v); }, target);
  };
  const auto encode = [&](Color value, ColorProfile profile, ColorSpace target) {
    return transfer(value, [profile](double v) { return color_math::encode_transfer(profile, v); }, target);
  };
  const auto linear_from = profile_color_space(from, true);
  auto linear = color_space_linear(c.space) ? c : decode(c, from, linear_from);
  if (from != to) {
    linear = color_math::apply_color_matrix(color_math::kProfileToLinearSrgb[static_cast<std::size_t>(from)],
                                        linear, ColorSpace::linear_srgb);
    linear = color_math::apply_color_matrix(color_math::kLinearSrgbToProfile[static_cast<std::size_t>(to)],
                                        linear, profile_color_space(to, true));
  }
  return color_space_linear(space) ? Color{linear.red, linear.green, linear.blue, linear.alpha, space}
                                   : encode(linear, to, space);
}
// Evaluated tints operate on RGB, never Lab axes or ink amounts. Keep RGB-only
// tint semantics; mixed models use working linear RGB. White is an exact identity.
[[nodiscard]] inline Color modulate_color(Color color, Color tint) noexcept {
  if (!color_space_non_rgb(tint.space) &&
      tint.red == 1.0 && tint.green == 1.0 && tint.blue == 1.0) {
    color.alpha *= tint.alpha;
    return color;
  }
  if (!color_space_non_rgb(color.space) &&
      color.red == 1.0 && color.green == 1.0 && color.blue == 1.0) {
    tint.alpha *= color.alpha;
    return tint;
  }
  const auto space = color_space_non_rgb(color.space) || color_space_non_rgb(tint.space)
      ? ColorSpace::linear_srgb : color.space;
  color = color_in_space(color, space);
  tint = color_in_space(tint, space);
  color.red *= tint.red;
  color.green *= tint.green;
  color.blue *= tint.blue;
  color.alpha *= tint.alpha;
  return color;
}

// Assign Profile keeps the RGB numbers and changes their interpretation; Convert
// to Profile preserves appearance. Both keep alpha and encoded versus linear.
// Conversion is unclamped: colors outside the destination gamut keep negative or
// above-one components rather than being clipped. Lab colors are
// profile-independent and CMYK follows the document CMYK profile, so both leave
// them unchanged.
enum class ColorProfileChange : std::uint8_t { assign, convert };
[[nodiscard]] inline Color color_to_profile(Color c, ColorProfile profile,
                                            ColorProfileChange change) noexcept {
  if (color_space_non_rgb(c.space)) return c;
  const auto space = profile_color_space(profile, color_space_linear(c.space));
  if (change == ColorProfileChange::convert) return color_in_space(c, space);
  c.space = space;
  return c;
}
// Quantization is reserved for explicit SDR UI/file boundaries.
[[nodiscard]] inline std::uint8_t sdr_byte(double v) noexcept {
  return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
}
[[nodiscard]] std::string color_serialized(Color color);
[[nodiscard]] std::optional<Color> parse_color_serialized(std::string_view value) noexcept;
// "#RRGGBB" or "#RRGGBBAA" text for a color, and its parse.
[[nodiscard]] std::string color_hex(Color color);
[[nodiscard]] std::optional<Color> parse_color_hex(std::string_view value) noexcept;

}  // namespace vecto::core
