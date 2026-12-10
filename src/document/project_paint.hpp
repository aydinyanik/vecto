#pragma once
#include "vecto/core/paint_layer.hpp"
#include <cstdint>
#include <string>
#include <string_view>
namespace vecto::core::project_storage {
std::string encode_paint(const PaintLayerIntent& layer);
void decode_paint(std::string_view bytes, PaintLayerIntent& layer);
// The pixel bytes decode_paint() will allocate for `bytes`, from the tile headers alone
// (nothing is decompressed). Throws on a truncated or over-count layer.
[[nodiscard]] std::uint64_t decoded_paint_bytes(std::string_view bytes, PaintPixelFormat format);
// The pixel bytes an already decoded layer holds, by the same measure.
[[nodiscard]] std::uint64_t decoded_paint_bytes(const PaintLayerIntent& layer) noexcept;

// Decoded Paint pixels this thread already holds while it decodes more: nested
// retained preset defaults keep their enclosing documents alive meanwhile.
// decoded_paint_fits() checks that a further `bytes` stays within
// image_limits::decoded_budget() on top of them, before anything is decompressed.
[[nodiscard]] bool decoded_paint_fits(std::uint64_t bytes);
class HeldDecodedPaint final {
 public:
  explicit HeldDecodedPaint(std::uint64_t bytes) noexcept;
  ~HeldDecodedPaint();
  HeldDecodedPaint(const HeldDecodedPaint&) = delete;
  HeldDecodedPaint& operator=(const HeldDecodedPaint&) = delete;

 private:
  std::uint64_t bytes_;
};
}
