#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {
// Mark vocabulary shared by the Halftone FX and the Halftone generator.
//
// Characters outlines each grapheme of a character set in one font; Shape Set
// uses referenced vector objects. Both are glyph sets: Order sorts them by ink
// coverage (Density, lightest first) or keeps the authored order (As Typed).
// Fit picks the glyph whose coverage matches the sampled tone at full cell size
// (Pick by Tone, classic ASCII art) or draws a per-cell random glyph scaled by
// tone (Scale by Tone). Cycle replaces a stable random share of the cells with
// glyphs that change Cycle Rate times per second.

// Lattice of the FX screen: square rows, hexagonal (offset) rows, or concentric
// rings around the owner's center.
enum class HalftoneGrid : std::uint8_t { square, hexagon, radial };
enum class HalftoneGlyphOrder : std::uint8_t { density, typed };
enum class HalftoneGlyphFit : std::uint8_t { tone, scale };

template <class T> inline constexpr auto halftone_mark_names = std::array<std::string_view, 0>{};
template <class T> inline constexpr auto halftone_mark_labels = std::array<std::string_view, 0>{};
template <> inline constexpr auto halftone_mark_names<HalftoneGrid> =
    std::array<std::string_view, 3>{"square", "hexagon", "radial"};
template <> inline constexpr auto halftone_mark_labels<HalftoneGrid> =
    std::array<std::string_view, 3>{"Square", "Hexagonal", "Radial"};
template <> inline constexpr auto halftone_mark_names<HalftoneGlyphOrder> =
    std::array<std::string_view, 2>{"density", "typed"};
template <> inline constexpr auto halftone_mark_labels<HalftoneGlyphOrder> =
    std::array<std::string_view, 2>{"By Density", "As Typed"};
template <> inline constexpr auto halftone_mark_names<HalftoneGlyphFit> =
    std::array<std::string_view, 2>{"tone", "scale"};
template <> inline constexpr auto halftone_mark_labels<HalftoneGlyphFit> =
    std::array<std::string_view, 2>{"Pick by Tone", "Scale by Tone"};

template <class T>
constexpr std::string_view halftone_mark_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < halftone_mark_names<T>.size() ? halftone_mark_names<T>[index] : std::string_view{};
}

template <class T>
constexpr std::optional<T> parse_halftone_mark(std::string_view text) noexcept {
  for (std::size_t index = 0; index < halftone_mark_names<T>.size(); ++index)
    if (text == halftone_mark_names<T>[index]) return static_cast<T>(index);
  return std::nullopt;
}

// Lightest to darkest, so As Typed and By Density agree for the default set.
inline constexpr std::string_view kHalftoneDefaultCharacters{" .:-=+*#%@"};
// The font bundled with the text bridge, identical on every machine.
inline constexpr std::string_view kHalftoneDefaultFontFamily{"Noto Sans"};
inline constexpr std::string_view kHalftoneDefaultFontStyle{"Regular"};
// Glyph sets hold at most this many graphemes or shapes.
inline constexpr std::size_t kHalftoneMaxGlyphs = 64;
inline constexpr std::size_t kHalftoneMaxCharacterBytes = 512;
inline constexpr std::size_t kHalftoneMaxFontNameBytes = 256;

// Valid UTF-8 without control characters, within the byte budget. Empty is
// valid (the mark draws nothing).
[[nodiscard]] bool valid_halftone_characters(std::string_view) noexcept;
[[nodiscard]] bool valid_halftone_font_name(std::string_view, bool allow_empty) noexcept;

// The Font Style text carries the weight and Italic (the weight list and the I
// button): a weight name, "Italic", or both, such as "Black" or "Light Italic".
// Other saved style names keep loading; these read weight and slant from any of
// them, ignoring case.
struct HalftoneFontWeight final {
  std::string_view name;
  int weight;
};
inline constexpr std::array<HalftoneFontWeight, 9> kHalftoneFontWeights{{
    {"Thin", 100}, {"Extra Light", 200}, {"Light", 300}, {"Regular", 400}, {"Medium", 500},
    {"Semi Bold", 600}, {"Bold", 700}, {"Extra Bold", 800}, {"Black", 900}}};

// ASCII case-insensitive search for a lower-case word in a style name.
[[nodiscard]] constexpr bool halftone_font_style_contains(std::string_view style, std::string_view word) noexcept {
  const auto lower = [](char value) {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
  };
  for (std::size_t start = 0; start + word.size() <= style.size(); ++start) {
    std::size_t matched = 0;
    while (matched < word.size() && lower(style[start + matched]) == word[matched]) {
      ++matched;
    }
    if (matched == word.size()) return true;
  }
  return false;
}

// CSS-style weight (100-900) named by a style; 400 when it names none.
[[nodiscard]] constexpr int halftone_font_style_weight(std::string_view style) noexcept {
  const auto has = [&](std::string_view word) { return halftone_font_style_contains(style, word); };
  // Compound names first: "extra light" also contains "light".
  if (has("extralight") || has("extra light") || has("ultralight") || has("ultra light")) return 200;
  if (has("semibold") || has("semi bold") || has("demibold") || has("demi bold")) return 600;
  if (has("extrabold") || has("extra bold") || has("ultrabold") || has("ultra bold")) return 800;
  if (has("thin") || has("hairline")) return 100;
  if (has("light")) return 300;
  if (has("medium")) return 500;
  if (has("bold")) return 700;
  if (has("black") || has("heavy")) return 900;
  return 400;
}

[[nodiscard]] constexpr bool halftone_font_style_italic(std::string_view style) noexcept {
  return halftone_font_style_contains(style, "italic") || halftone_font_style_contains(style, "oblique");
}

// The style text for a listed weight and the Italic switch; plain italic is "Italic".
[[nodiscard]] inline std::string halftone_font_style_name(int weight, bool italic) {
  std::string_view name = kHalftoneDefaultFontStyle;
  for (const auto& entry : kHalftoneFontWeights) {
    if (entry.weight == weight) name = entry.name;
  }
  if (!italic) return std::string(name);
  return weight == 400 ? std::string("Italic") : std::string(name) + " Italic";
}
} // namespace vecto::core
