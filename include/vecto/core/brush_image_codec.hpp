#pragma once
#include "vecto/core/brush.hpp"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Embedded brush images persist as base64 of a lossless 8-bit grayscale PNG.
// Encodings are cached by content (BrushImagePixels is immutable and hashed), so
// repeated saves, autosaves and library writes reuse them instead of re-encoding.
// Returns null when the image is empty or encoding fails.
[[nodiscard]] std::shared_ptr<const std::string> brush_image_png_base64(const BrushTextureImage& image);
// Encodes the uncached images in parallel before a sequential writer asks for them.
void prepare_brush_image_png(const std::vector<const BrushTextureImage*>& images);
// One document/library decode: identical encodings share one pixel buffer, and the
// unique decoded bytes are charged against kDecodedBrushImageBudget before allocation.
struct BrushImageDecodeState final {
  std::size_t bytes{};
  std::map<std::string_view, BrushImagePixels, std::less<>> decoded;
};
// Decodes each base64 PNG into its image, whose width/height were already read and
// must match the PNG header. New images decode in parallel. On failure `error`
// names the problem (the budget message names the limit).
[[nodiscard]] bool decode_brush_image_png(std::vector<std::pair<std::string_view, BrushTextureImage*>>& jobs,
                                          BrushImageDecodeState& state, std::string& error);
// PNG encodes performed so far (cache misses); used to verify cache reuse.
[[nodiscard]] std::size_t brush_image_png_encode_count() noexcept;

}  // namespace vecto::core
