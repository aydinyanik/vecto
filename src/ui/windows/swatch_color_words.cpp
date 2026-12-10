#include "swatch_color_words.hpp"

#include "vecto/core/color_animation.hpp"

#include <QtCore/QStringList>
#include <QtCore/QStringView>
#include <QtGui/QColor>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {
namespace {

// Basic families by HSV hue band and tone: broad, so "blue" finds every blue.
enum class Tone { chromatic, pink, brown, black, white, gray };
struct Family final {
  const char* word;
  Tone tone;
  double from{}, to{};  // HSV hue band in degrees; `from > to` wraps through 0.
  double max_value{1.0};  // Navy is a dark blue.
};
constexpr Family kFamilies[]{
    {"red", Tone::chromatic, 345, 15},     {"orange", Tone::chromatic, 15, 45},
    {"yellow", Tone::chromatic, 45, 70},   {"gold", Tone::chromatic, 38, 58},
    {"lime", Tone::chromatic, 70, 100},    {"green", Tone::chromatic, 70, 165},
    {"teal", Tone::chromatic, 160, 195},   {"cyan", Tone::chromatic, 165, 200},
    {"aqua", Tone::chromatic, 165, 200},   {"turquoise", Tone::chromatic, 160, 190},
    {"blue", Tone::chromatic, 195, 255},   {"navy", Tone::chromatic, 210, 250, 0.55},
    {"indigo", Tone::chromatic, 235, 270}, {"purple", Tone::chromatic, 255, 300},
    {"violet", Tone::chromatic, 255, 300}, {"magenta", Tone::chromatic, 290, 335},
    {"pink", Tone::pink},                  {"brown", Tone::brown},
    {"black", Tone::black},                {"white", Tone::white},
    {"gray", Tone::gray},                  {"grey", Tone::gray},
};

// Design and pigment names: a reference color and a radius in OKLab, so "olive"
// finds colors near olive rather than a whole hue band.
struct Named final {
  const char* word;
  const char* hex;
  double radius{0.09};
};
constexpr Named kNamed[]{
    // Neutrals and earth tones.
    {"beige", "#E8DCC4", 0.06},      {"cream", "#FFF8DC", 0.05},       {"ivory", "#FFFFF0", 0.04},
    {"tan", "#D2B48C", 0.07},        {"khaki", "#C3B091", 0.07},       {"sand", "#D8C49A", 0.07},
    {"taupe", "#8B7D70", 0.07},      {"charcoal", "#36454F", 0.07},    {"slate", "#708090", 0.07},
    {"silver", "#C0C0C0", 0.05},     {"chocolate", "#5C3317", 0.08},   {"coffee", "#6F4E37", 0.08},
    {"caramel", "#C68E17", 0.08},    {"rust", "#B7410E", 0.09},        {"terracotta", "#E2725B", 0.08},
    {"copper", "#B87333", 0.08},     {"bronze", "#CD7F32", 0.08},
    // Reds and pinks.
    {"maroon", "#800000", 0.09},     {"burgundy", "#800020", 0.09},    {"wine", "#722F37", 0.08},
    {"crimson", "#DC143C", 0.09},    {"scarlet", "#FF2400", 0.09},     {"cherry", "#D2042D", 0.09},
    {"ruby", "#9B111E", 0.09},       {"raspberry", "#E30B5C", 0.09},   {"rose", "#F4628A", 0.10},
    {"blush", "#DE5D83", 0.08},      {"coral", "#FF7F50", 0.09},       {"salmon", "#FA8072", 0.08},
    {"peach", "#FFCBA4", 0.07},      {"apricot", "#FBCEB1", 0.07},
    // Yellows and oranges.
    {"amber", "#FFBF00", 0.09},      {"mustard", "#E1AD01", 0.08},     {"ochre", "#CC7722", 0.09},
    {"lemon", "#FFF44F", 0.09},      {"butter", "#FFE58F", 0.07},
    // Greens.
    {"olive", "#808000", 0.09},      {"chartreuse", "#7FFF00", 0.10},  {"mint", "#98FF98", 0.09},
    {"sage", "#9CAF88", 0.08},       {"forest", "#228B22", 0.10},      {"emerald", "#50C878", 0.09},
    {"jade", "#00A86B", 0.09},       {"seafoam", "#93E9BE", 0.08},     {"aquamarine", "#7FFFD4", 0.09},
    // Blues.
    {"sky", "#87CEEB", 0.09},        {"azure", "#007FFF", 0.10},       {"cobalt", "#0047AB", 0.10},
    {"sapphire", "#0F52BA", 0.10},   {"cerulean", "#007BA7", 0.09},    {"denim", "#1560BD", 0.09},
    {"steel", "#4682B4", 0.08},      {"periwinkle", "#CCCCFF", 0.07},
    // Purples.
    {"lavender", "#B4A7D6", 0.08},   {"lilac", "#C8A2C8", 0.08},       {"mauve", "#B784A7", 0.08},
    {"plum", "#8E4585", 0.09},       {"orchid", "#DA70D6", 0.09},      {"fuchsia", "#FF00FF", 0.10},
    {"eggplant", "#614051", 0.08},
    // Paint pigments.
    {"ultramarine", "#1F2EB8", 0.10},  {"prussian blue", "#003153", 0.09}, {"cadmium red", "#E30022", 0.09},
    {"cadmium yellow", "#FFF600", 0.09}, {"alizarin", "#E32636", 0.09},    {"burnt sienna", "#8A3324", 0.10},
    {"raw sienna", "#D68A59", 0.09},   {"burnt umber", "#6E260E", 0.09},   {"raw umber", "#826644", 0.09},
    {"yellow ochre", "#CB9D06", 0.09}, {"viridian", "#40826D", 0.09},      {"sap green", "#507D2A", 0.09},
    {"payne's gray", "#536878", 0.08},
};

// Modifiers narrow any color name by OKLCH lightness, chroma or temperature.
enum Modifier : std::uint32_t {
  kLight = 1u << 0, kDark = 1u << 1, kPastel = 1u << 2, kMuted = 1u << 3,
  kVivid = 1u << 4, kNeon = 1u << 5, kWarm = 1u << 6, kCool = 1u << 7, kEarthy = 1u << 8,
};
struct ModifierWord final {
  const char* word;
  std::uint32_t bit;
};
constexpr ModifierWord kModifiers[]{
    {"light", kLight},  {"pale", kLight},     {"dark", kDark},       {"deep", kDark},
    {"pastel", kPastel}, {"muted", kMuted},   {"dusty", kMuted},     {"soft", kMuted},
    {"vivid", kVivid},  {"bright", kVivid},   {"saturated", kVivid}, {"neon", kNeon},
    {"warm", kWarm},    {"cool", kCool},      {"earthy", kEarthy},   {"earth", kEarthy},
};
constexpr std::uint32_t kLightnessModifiers = kLight | kDark | kPastel;

QString normalized(const QString& text) {
  auto result = text.toLower();
  result.replace(QLatin1Char('-'), QLatin1Char(' '));
  result.replace(QLatin1Char('_'), QLatin1Char(' '));
  result.remove(QLatin1Char('\''));
  return result.simplified();
}

QString normalized(const char* word) { return normalized(QString::fromLatin1(word)); }

template <typename Entry, std::size_t N>
int find_word(const Entry (&entries)[N], const QString& text, bool prefix) {
  for (std::size_t i = 0; i < N; ++i) {
    const auto word = normalized(entries[i].word);
    if (prefix ? word.startsWith(text) : word == text) return static_cast<int>(i);
  }
  return -1;
}

std::optional<std::uint32_t> modifier_bit(const QString& token, bool prefix) {
  const int index = find_word(kModifiers, token, prefix);
  if (index < 0) return std::nullopt;
  return kModifiers[static_cast<std::size_t>(index)].bit;
}

bool in_band(double hue, double from, double to) {
  return from <= to ? hue >= from && hue < to : hue >= from || hue < to;
}

bool family_matches(const Family& family, core::Color color) {
  const auto srgb = core::color_in_space(color, core::ColorSpace::srgb);
  const auto hsv = QColor::fromRgbF(static_cast<float>(std::clamp(srgb.red, 0.0, 1.0)),
                                    static_cast<float>(std::clamp(srgb.green, 0.0, 1.0)),
                                    static_cast<float>(std::clamp(srgb.blue, 0.0, 1.0)));
  // An achromatic color reports hue -1.
  const double hue = std::max(0.0, static_cast<double>(hsv.hsvHueF())) * 360.0;
  const double saturation = static_cast<double>(hsv.hsvSaturationF());
  const double value = static_cast<double>(hsv.valueF());
  const bool neutral = saturation < 0.15 || value < 0.12;
  switch (family.tone) {
    case Tone::black: return value < 0.18;
    case Tone::white: return saturation < 0.12 && value > 0.88;
    case Tone::gray: return saturation < 0.15 && value >= 0.18 && value <= 0.88;
    case Tone::brown: return !neutral && in_band(hue, 10, 50) && value < 0.65;
    case Tone::pink:
      return !neutral && value > 0.55 && (in_band(hue, 300, 350) || (in_band(hue, 345, 15) && saturation < 0.6));
    case Tone::chromatic:
      return !neutral && in_band(hue, family.from, family.to) && value <= family.max_value;
  }
  return false;
}

const std::vector<core::OklchColor>& named_references() {
  static const auto references = [] {
    std::vector<core::OklchColor> result;
    for (const auto& named : kNamed)
      result.push_back(core::animation_oklch(core::parse_color_hex(named.hex).value_or(core::Color{})));
    return result;
  }();
  return references;
}

// OKLab distance; with a lightness modifier only hue and chroma count, so
// "dark olive" finds dark colors of olive's hue and strength.
bool near_reference(const core::OklchColor& reference, double radius, std::uint32_t modifiers,
                    const core::OklchColor& color) {
  const double hue_delta = (color.hue - reference.hue) * std::numbers::pi / 180.0;
  // Hue difference as a chord in the chroma plane (zero for a neutral), weighted
  // double: a hue shift changes a color's name sooner than lightness or chroma do
  // (plain OKLab let a clear green count as olive).
  const double hue_chord = 4.0 * std::sqrt(color.chroma * reference.chroma) * std::sin(hue_delta / 2.0);
  const double chroma_delta = color.chroma - reference.chroma;
  const double lightness_delta = (modifiers & kLightnessModifiers) ? 0.0 : color.lightness - reference.lightness;
  const double distance = std::sqrt(lightness_delta * lightness_delta + chroma_delta * chroma_delta + hue_chord * hue_chord);
  return distance <= radius;
}

bool named_matches(int index, std::uint32_t modifiers, const core::OklchColor& color) {
  return near_reference(named_references()[static_cast<std::size_t>(index)],
                        kNamed[static_cast<std::size_t>(index)].radius, modifiers, color);
}

// Find Similar: a little wider than a named color, so neighbours of the swatch show.
constexpr double kSimilarRadius = 0.1;
const QString kSimilarPrefix = QStringLiteral("similar to ");

bool modifiers_match(std::uint32_t modifiers, const core::OklchColor& color) {
  const double l = color.lightness, c = color.chroma, h = color.hue;
  const bool tinted = c >= 0.006;  // Pure grays are neither warm nor cool.
  if ((modifiers & kLight) && l < 0.72) return false;
  if ((modifiers & kDark) && l > 0.48) return false;
  if ((modifiers & kPastel) && (l < 0.78 || c < 0.02 || c > 0.13)) return false;
  if ((modifiers & kMuted) && (c < 0.025 || c > 0.09)) return false;
  if ((modifiers & kVivid) && c < 0.15) return false;
  if ((modifiers & kNeon) && (c < 0.18 || l < 0.6)) return false;
  // OKLCH hue: red ≈ 29°, yellow ≈ 110°, cyan ≈ 195°, blue ≈ 264°, magenta ≈ 328°.
  if ((modifiers & kWarm) && !(tinted && (h < 115.0 || h >= 340.0))) return false;
  if ((modifiers & kCool) && !(tinted && h >= 150.0 && h <= 300.0)) return false;
  if ((modifiers & kEarthy) && (l < 0.3 || l > 0.75 || c < 0.03 || c > 0.13 || h < 30.0 || h > 115.0)) return false;
  return true;
}

}  // namespace

std::optional<ColorQuery> parse_color_query(const QString& text) {
  ColorQuery query;
  const auto simplified = text.simplified();
  QStringView similar;
  if (simplified.startsWith(kSimilarPrefix, Qt::CaseInsensitive)) similar = QStringView(simplified).mid(kSimilarPrefix.size());
  else if (simplified.startsWith(QLatin1Char('~'))) similar = QStringView(simplified).mid(1).trimmed();
  if (!similar.isEmpty()) {
    auto hex = similar.toString();
    if (!hex.startsWith(QLatin1Char('#'))) hex.prepend(QLatin1Char('#'));
    query.similar = core::parse_color_hex(hex.toStdString());
    return query.similar ? std::optional{query} : std::nullopt;
  }
  auto tokens = normalized(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
  // Leading whole-word modifiers ("dark", "warm pastel"), then the color name.
  while (!tokens.isEmpty()) {
    const auto bit = modifier_bit(tokens.front(), false);
    if (!bit) break;
    query.modifiers |= *bit;
    tokens.removeFirst();
  }
  const auto rest = tokens.join(QLatin1Char(' '));
  if (rest.isEmpty()) return query.modifiers ? std::optional{query} : std::nullopt;
  // Whole names first, then a prefix of three or more letters while typing.
  for (const bool prefix : {false, true}) {
    if (prefix && rest.size() < 3) break;
    if (query.family = find_word(kFamilies, rest, prefix); query.family >= 0) return query;
    if (query.named = find_word(kNamed, rest, prefix); query.named >= 0) return query;
  }
  // A modifier still being typed ("pas" → pastel).
  if (tokens.size() == 1 && rest.size() >= 3)
    if (const auto bit = modifier_bit(rest, true)) {
      query.modifiers |= *bit;
      return query;
    }
  return std::nullopt;
}

bool color_query_matches(const ColorQuery& query, core::Color color) {
  if (query.similar)
    return near_reference(core::animation_oklch(*query.similar), kSimilarRadius, 0, core::animation_oklch(color));
  if (query.family >= 0 && !family_matches(kFamilies[static_cast<std::size_t>(query.family)], color)) return false;
  const auto oklch = core::animation_oklch(color);
  if (query.named >= 0 && !named_matches(query.named, query.modifiers, oklch)) return false;
  return modifiers_match(query.modifiers, oklch);
}

}  // namespace vecto::ui::windows
