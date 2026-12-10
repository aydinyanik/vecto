#pragma once

#include "vecto/application/output_batch.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vecto::application {

// Sprite sheets (OUTPUT-006): a PNG frame range packed row by row into one image,
// with transparent padding around and between the frames.
inline constexpr std::uint64_t kMaximumSpriteSheetPixels = 16ULL * 1024 * 1024;

struct SpriteSheetLayout final {
  std::uint32_t frames{}, columns{}, rows{};
  std::uint32_t cell_width{}, cell_height{}, padding{};
  std::uint32_t width{}, height{};
  [[nodiscard]] std::uint32_t cell_x(std::uint32_t index) const noexcept {
    return padding + (index % columns) * (cell_width + padding);
  }
  [[nodiscard]] std::uint32_t cell_y(std::uint32_t index) const noexcept {
    return padding + (index / columns) * (cell_height + padding);
  }
};

// Throws when the sheet would exceed the 16384-pixel axis or 16 Mi-pixel limit.
[[nodiscard]] SpriteSheetLayout sprite_sheet_layout(std::uint32_t frames, std::uint32_t cell_width,
                                                    std::uint32_t cell_height, const core::RasterExportPreset&);

// A named frame range of the sheet, from an artboard marker with a duration.
struct SpriteSheetTag final {
  std::string name;
  std::uint32_t from{}, to{};  // Inclusive sheet frame indices.
};
[[nodiscard]] std::vector<SpriteSheetTag> sprite_sheet_tags(const core::ArtboardIntent&, OutputFrameRange);

struct SpriteSheetFrames final {
  std::string image;   // The sheet's file name, as the JSON refers to it.
  std::string stem;    // Frame names are <stem>_<frame number>.
  double fps{24};
  OutputFrameRange range;
  std::vector<SpriteSheetTag> tags;
};
// Frame data in the widely read "JSON hash" layout (frames + meta, Aseprite-style
// durations and frameTags), so game engines and sprite importers load it as is.
[[nodiscard]] std::string sprite_sheet_json(const SpriteSheetLayout&, const SpriteSheetFrames&);

}  // namespace vecto::application
