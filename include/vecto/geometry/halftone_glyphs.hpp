#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/halftone_marks.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::geometry {
// One Halftone mark of a glyph set (Characters or Shape Set) in unit cell space:
// centered on the origin, its larger extent at most 1. A null path is a blank
// mark (a space). Coverage is its ink area as a share of the unit square.
struct HalftoneGlyph final {
  std::shared_ptr<const core::CanonicalPath> path;
  double coverage{};
  friend bool operator==(const HalftoneGlyph& a, const HalftoneGlyph& b) {
    return a.coverage == b.coverage && (a.path == b.path || (a.path && b.path && *a.path == *b.path));
  }
};

// Ordered glyphs plus a content key for renderer caches (atlas textures).
struct HalftoneGlyphSet final {
  std::vector<HalftoneGlyph> glyphs;
  core::ContentFingerprint key{};
  friend bool operator==(const HalftoneGlyphSet& a, const HalftoneGlyphSet& b) {
    return a.key == b.key && a.glyphs.size() == b.glyphs.size();
  }
};

struct HalftoneCharacterGlyphs final {
  std::vector<HalftoneGlyph> glyphs;
  std::string warning;  // Empty unless the font or text could not be used as authored.
};

// Outlines each grapheme of `characters` in the named font (document fonts and
// installed system fonts; missing faces fall back). All glyphs share one scale:
// the font's line height spans the unit cell, so a period stays small. Each is
// centered on its own advance box. Results are cached by text and font.
[[nodiscard]] HalftoneCharacterGlyphs halftone_character_glyphs(
    std::string_view characters, std::string_view family, std::string_view style);

// Centers a vector shape on the origin and scales its larger extent to 1.
[[nodiscard]] HalftoneGlyph normalized_halftone_shape(const core::CanonicalPath&);

// Ink area of a unit-space path (flattened, honoring its fill rule).
[[nodiscard]] double halftone_glyph_coverage(const core::CanonicalPath&);

// Sorts by coverage (lightest first, stable) for Density and fills the key.
[[nodiscard]] HalftoneGlyphSet make_halftone_glyph_set(std::vector<HalftoneGlyph>, core::HalftoneGlyphOrder);

// The glyph a cell draws. Tone is the remapped ink demand in 0..1. Pick by Tone
// chooses by coverage rank; Scale by Tone chooses by `pick` (a per-cell random
// value in 0..1). A cycling cell uses `cycle_pick` instead.
[[nodiscard]] std::size_t halftone_glyph_index(std::size_t count, double tone, core::HalftoneGlyphFit fit,
    double pick, bool cycling, double cycle_pick) noexcept;
} // namespace vecto::geometry
