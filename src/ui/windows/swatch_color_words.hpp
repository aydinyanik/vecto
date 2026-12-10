#pragma once

#include "vecto/core/color.hpp"

#include <QtCore/QString>

#include <cstdint>
#include <optional>

namespace vecto::ui::windows {

// Swatch search by color description, matched against color values, not names:
// optional modifiers ("dark", "pastel", "warm", ...) followed by an optional color
// name, either a basic family ("blue", "pink", "gray") or a design or pigment name
// ("olive", "coral", "burnt sienna"). Three letters of the last word are enough.
// "similar to #RRGGBB" (or "~#RRGGBB", from right-click › Find Similar) finds colors
// close to that one.
struct ColorQuery final {
  int family{-1};            // Index into the family table, or -1.
  int named{-1};             // Index into the named color table, or -1.
  std::uint32_t modifiers{}; // Bit per modifier.
  std::optional<core::Color> similar;
  friend bool operator==(const ColorQuery&, const ColorQuery&) = default;
};

// Empty when the text is not a color description (then only names and hex match).
[[nodiscard]] std::optional<ColorQuery> parse_color_query(const QString& text);

[[nodiscard]] bool color_query_matches(const ColorQuery& query, core::Color color);

}  // namespace vecto::ui::windows
