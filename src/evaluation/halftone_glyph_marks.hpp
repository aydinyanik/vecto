#pragma once
#include "vecto/core/evaluator.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
// One mark of a Halftone generator: its draw items plus the transform that
// centers them on the origin with a larger extent of 1. A mark without items
// is blank (a space) and draws nothing.
struct HalftoneMark final {
  std::vector<DrawItem> items;
  AffineTransform normalize;
};

// The marks of a glyph shape (Characters or Shape Set) in glyph order: by ink
// coverage (lightest first) for Density, as authored for As Typed. Characters
// marks use the generator's own appearance; Shape Set marks keep each
// referenced object's items and appearance.
struct HalftoneMarkSet final {
  std::vector<HalftoneMark> marks;
  std::optional<std::string> error;   // The generator cannot draw.
  std::optional<std::string> notice;  // Drawn, but not exactly as authored.
};
[[nodiscard]] HalftoneMarkSet halftone_glyph_marks(const Document&, const GenerateModifierIntent&,
    const GeometryReferenceResolver&, std::optional<EvaluationWarning>& appearance_warning);

// A stable value in [0, 1) per seed, cell and purpose.
[[nodiscard]] double halftone_cell_random(std::uint32_t seed, std::uint32_t cell, std::uint64_t salt) noexcept;
} // namespace vecto::core
