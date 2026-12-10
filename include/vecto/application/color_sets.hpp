#pragma once
// Color Sets (docs/features/color-sets.md): short ordered color lists for the Paint
// Brush, plus one loose color in use outside them. Per-user tool state, like the brush
// ink and the Color Mixer; never document intent.

#include "vecto/core/color.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {

inline constexpr std::size_t kColorSetMaximumColors = 8;
inline constexpr std::size_t kColorSetMaximumSets = 16;

// A color and the Global swatch it was picked from (Fill links to it); empty when plain.
struct ColorSetColor final {
  core::Color color;
  core::Uuid swatch;
  friend bool operator==(const ColorSetColor&, const ColorSetColor&) = default;
};

struct ColorSet final {
  std::vector<ColorSetColor> colors;
  // The set's active color; remembered while the loose color is in use.
  std::size_t active{};
  friend bool operator==(const ColorSet&, const ColorSet&) = default;
};

class ColorSets final {
 public:
  enum class Toggle { added, removed, started, full };

  [[nodiscard]] const std::vector<ColorSet>& sets() const noexcept { return sets_; }
  // The current set; empty only when there are no sets.
  [[nodiscard]] std::optional<std::size_t> current() const noexcept { return current_; }
  [[nodiscard]] bool loose_active() const noexcept { return loose_active_ || !current_; }
  [[nodiscard]] const ColorSetColor& loose() const noexcept { return loose_; }
  // The color the brush paints with.
  [[nodiscard]] ColorSetColor ink() const;

  // The brush ink changed outside the sets (swatch click, mixer pick, C sample). It
  // selects the matching color of the current set, or becomes the loose color.
  bool ink_changed(const ColorSetColor& ink);
  // Edits the color in use in place: the active set color or the loose color.
  // Refuses (false) a color already in the current set at another position.
  bool edit_active(const ColorSetColor& color);
  // Shift+click: removes a color of the current set, otherwise adds it after the
  // active color and selects it. While the loose color is in use, starts a new set of
  // the loose color and `color`.
  Toggle toggle(const ColorSetColor& color);
  // Hold C, release with Shift: adds `variant` after the active color and keeps
  // `original` there; while the loose color is in use, starts a set of both.
  Toggle add_variant(const ColorSetColor& original, const ColorSetColor& variant);
  // Adds the loose color to the current set (Shift+click the loose chip).
  Toggle add_loose();
  // Next (+1) or previous (-1) color of the current set; from the loose color, the
  // set's active color. False when there is no set.
  bool cycle(int step);
  bool activate(std::size_t set, std::size_t index);
  void activate_loose();
  bool remove(std::size_t set, std::size_t index);
  bool remove_set(std::size_t set);
  // Moves a color within its set to position `to` (before the color now there).
  bool move(std::size_t set, std::size_t from, std::size_t to);
  // The loose color dropped onto a set color replaces it, or between colors adds it.
  bool replace_with_loose(std::size_t set, std::size_t index);
  bool insert_loose(std::size_t set, std::size_t index);

  [[nodiscard]] std::string serialize() const;
  // Malformed text yields empty sets.
  [[nodiscard]] static ColorSets parse(std::string_view text);
  friend bool operator==(const ColorSets&, const ColorSets&) = default;

 private:
  [[nodiscard]] std::optional<std::size_t> find(std::size_t set, const ColorSetColor& color) const;
  Toggle start_set(std::vector<ColorSetColor> colors);
  bool insert(std::size_t set, std::size_t index, const ColorSetColor& color);

  std::vector<ColorSet> sets_;
  std::optional<std::size_t> current_;
  ColorSetColor loose_{core::Color{0, 0, 0, 255}, {}};
  bool loose_active_{true};
};

}  // namespace vecto::application
