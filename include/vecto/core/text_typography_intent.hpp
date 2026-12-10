#pragma once
#include "vecto/core/color.hpp"
#include "vecto/core/linked_font.hpp"

#include <array>
#include <map>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace vecto::core {

// Sparse, typed authored values. The typography registry owns their defaults,
// ranges and sampling semantics; evaluated styles never enter these maps.
using TextTypographyValue = std::variant<double, bool, std::string>;
using TextTypographyValues = std::map<std::string, TextTypographyValue, std::less<>>;

struct FontRequest final {
  std::string family{"Noto Sans"};
  std::string style{"Regular"};
  double weight{400.0};
  std::uint16_t stretch{100};
  friend bool operator==(const FontRequest&, const FontRequest&) = default;
};

// A weight edit must not freeze the family, style or width of a rich-text run.
struct TextFontOverride final {
  std::optional<std::string> family;
  std::optional<std::string> style;
  std::optional<double> weight;
  std::optional<std::uint16_t> stretch;
  TextFontOverride() = default;
  TextFontOverride(const FontRequest& font)
      : family(font.family), style(font.style), weight(font.weight), stretch(font.stretch) {}
  [[nodiscard]] FontRequest resolve(const FontRequest& base) const {
    return {family.value_or(base.family), style.value_or(base.style),
            weight.value_or(base.weight), stretch.value_or(base.stretch)};
  }
  [[nodiscard]] bool empty() const noexcept { return !family && !style && !weight && !stretch; }
  friend bool operator==(const TextFontOverride&, const TextFontOverride&) = default;
};

// Stable formatting anchors are independent of normalized shaping/paint spans.
// Deleting their contents collapses an anchor; subsequent inserted text inherits
// the range. Its animation track identity does not depend on current byte offsets.
struct TextSourceRange final {
  std::size_t start{}, end{};
  friend bool operator==(const TextSourceRange&, const TextSourceRange&) = default;
};

struct CharacterSelectionSet final {
  std::string id;
  std::string name;
  std::vector<TextSourceRange> ranges;
  friend bool operator==(const CharacterSelectionSet&, const CharacterSelectionSet&) = default;
};

struct TextFormattingRange final {
  std::string id;
  std::size_t start{}, end{};
  friend bool operator==(const TextFormattingRange&, const TextFormattingRange&) = default;
};

enum class TextAlignment : std::uint8_t { start, center, end };
enum class TextLayoutMode : std::uint8_t { point, area };

struct TextStyleOverride final {
  std::optional<TextFontOverride> font;
  std::optional<double> size;
  TextTypographyValues typography;
  std::optional<Color> color;
  std::optional<std::array<double, 6>> glyph_transform;
  [[nodiscard]] bool empty() const noexcept;
  friend bool operator==(const TextStyleOverride &,
                         const TextStyleOverride &) = default;
};

} // namespace vecto::core
