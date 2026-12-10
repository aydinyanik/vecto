#pragma once
// GAME-044: atlas Sizes, the scale variants of a character's pages (runtime/spec/format.md
// section 21, optional feature bit 19 `atlas_variants`).
//
// Every Size has the same number of pages and the same layout, scaled by a power of two, so a
// pose's texture coordinates and page indices hold for every Size: an engine draws a page
// index `page` with the texture of file page `atlas_size_page(character, size, page)`. Without
// the bit, a character has one Size holding all its pages.
#include "vecto_runtime/character.hpp"

#include <cstdint>

namespace vecto_runtime {

// Sizes of the atlas (at least 1); Size 0 is the main Size, whose pages the regions measure.
std::uint32_t atlas_size_count(const Character& character) noexcept;
// Pages of one Size (every Size has as many).
std::uint32_t atlas_size_page_count(const Character& character) noexcept;
// A Size's texels per main-Size texel (its pages' scale over page 0's); 1 for Size 0.
double atlas_size_ratio(const Character& character, std::uint32_t size) noexcept;
// The file page holding page `page` of Size `size`.
std::uint32_t atlas_size_page(const Character& character, std::uint32_t size, std::uint32_t page) noexcept;
// The Size whose ratio is nearest to `ratio` (by factors of two; a tie takes the larger).
std::uint32_t pick_atlas_size(const Character& character, double ratio) noexcept;

// The rules of section 21; runs inside validate_character. On failure fills `status`.
bool validate_atlas_variants(const Character& character, LoadStatus& status);

}  // namespace vecto_runtime
