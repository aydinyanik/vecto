#pragma once
// GAME-044: the atlas options of a Game Character export (docs/features/game-character-export.md
// "Atlas options", runtime/spec/format.md section 21): the Sizes written, pages of at most the
// Page Size, and Alpha Straight with edge bleed.
//
// Every Size shares one layout. Pictures are measured on the main Size (1x when checked,
// otherwise the largest) on a grid of the smallest Size, so a picture at another Size is the
// main picture's rectangle times that Size's ratio (a power of two). A region therefore has the
// same page, the same texture coordinates and the same quad at every Size; only the page
// texture differs. The default settings (1x only, 4096-pixel pages, premultiplied) reproduce the
// export before these options byte for byte.
#include "vecto/application/game_character_export.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {

// The Sizes the settings write: [0] the main Size, then the others by ascending factor.
[[nodiscard]] std::vector<GameCharacterAtlasSize> game_character_atlas_sizes(const core::GameCharacterIntent&);
// Main-Size texels per texel of the smallest Size (1, 2 or 4).
[[nodiscard]] std::uint32_t game_character_atlas_grid(const core::GameCharacterIntent&);

// Places every region (the cutouts', then the sequences' pictures) on the main Size's pages and
// draws those pages from the regions' own pictures. Returns why it cannot (a picture larger
// than one page at the largest Size, in a plain sentence), or an empty string.
[[nodiscard]] std::string lay_out_game_character_pages(GameCharacterAtlas&, const GameCharacterPlan&);

// After the layout is final: draws the other Sizes' pages, and with Alpha Straight stores every
// page straight with edge bleed.
void finish_game_character_pages(GameCharacterAtlas&, const GameCharacterPlan&);

// Straight alpha with edge bleed (runtime/spec/format.md section 21.3): each texel's colour is
// divided by its alpha; then `rings` times, each transparent texel next to a coloured one takes
// the average colour of its coloured neighbours (alpha stays 0), so bilinear filtering of
// straight colour shows no dark fringe.
[[nodiscard]] std::vector<std::uint8_t> straight_game_character_page(std::span<const std::uint8_t> premultiplied,
                                                                     std::uint32_t width, std::uint32_t height,
                                                                     std::uint32_t rings);

// Every page in file order: the main Size's pages, then each other Size's.
struct GameCharacterPageView final {
  std::uint32_t width{}, height{};
  std::span<const std::uint8_t> rgba8;
  double factor{1};     // its Size
  std::size_t index{};  // within its Size
};
[[nodiscard]] std::vector<GameCharacterPageView> game_character_pages(const GameCharacterAtlas&);
// Pages of one Size (all Sizes have as many).
[[nodiscard]] std::size_t game_character_main_page_count(const GameCharacterAtlas&) noexcept;
// PNG bytes of one page: premultiplied pages as encode_game_character_atlas stores them,
// straight pages byte for byte (their transparent texels keep the bled colour).
[[nodiscard]] std::vector<std::uint8_t> encode_game_character_page(std::uint32_t width, std::uint32_t height,
                                                                   std::span<const std::uint8_t> rgba8,
                                                                   bool straight, std::stop_token = {});
// The file name of every page in page order: `first` (the main Size's first page), then the
// others named after its stem.
[[nodiscard]] std::vector<std::string> game_character_page_names(const GameCharacterPlan&, const GameCharacterAtlas&,
                                                                 std::string_view first);
// Fills `files.png` (the first page, named `files.atlas_file`) and `files.more_pages` (every
// other page, named after the first page's stem), in page order.
void encode_game_character_page_files(const GameCharacterPlan&, const GameCharacterAtlas&, GameCharacterFiles& files,
                                      std::stop_token = {});
// The export after the atlas (game_character_writer.cpp): JSON, fitted corrections, the page
// PNGs when `pages`, the binary and the runtime check, into `result.files`/`conformance`.
void write_game_character_files(GameCharacterSnapshot&, GameCharacterExport& result, bool pages,
                                std::stop_token = {});
// The page file stem: the Shared Atlas name when set, otherwise the character's file name.
[[nodiscard]] std::string game_character_page_stem(const GameCharacterPlan&);
// "<stem>@<scale>x_<index>.png", scale = Atlas Scale times the Size's factor.
[[nodiscard]] std::string game_character_page_file(std::string_view stem, double atlas_scale, double factor,
                                                   std::size_t index);

}  // namespace vecto::application
