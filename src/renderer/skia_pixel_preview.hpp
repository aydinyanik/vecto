#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/playback_cache.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

class SkCanvas;

namespace vecto::renderer {

// View > Pixel Preview (OUTPUT-005): one finished export-pipeline frame of the active
// artboard at its active render setting. The canvas draws it over the board with hard
// pixels instead of the live artwork. Immutable once built; any thread may draw it.
class PixelPreviewImage final {
 public:
  // `rect` is the board-space area the frame covers (bleed included).
  PixelPreviewImage(core::Uuid artboard, core::Rect rect, std::shared_ptr<const core::PlaybackPixels> pixels);
  // A frame from premultiplied linear-sRGB float pixels (width * height, top row first),
  // such as the Separations Preview's simulated plates. Invalid when the sizes disagree.
  [[nodiscard]] static std::shared_ptr<const PixelPreviewImage> from_linear(core::Uuid artboard, core::Rect rect,
      std::uint32_t width, std::uint32_t height, std::span<const std::array<float, 4>> rgba);
  ~PixelPreviewImage();
  PixelPreviewImage(const PixelPreviewImage&) = delete;
  PixelPreviewImage& operator=(const PixelPreviewImage&) = delete;

  [[nodiscard]] const core::Uuid& artboard() const noexcept { return artboard_; }
  [[nodiscard]] const core::Rect& rect() const noexcept { return rect_; }
  [[nodiscard]] bool valid() const noexcept;
  // Draws the frame over rect() in the canvas's board space, nearest-sampled.
  void draw(SkCanvas&) const;
  // Premultiplied 8-bit sRGB RGBA rows for widget display; empty when invalid.
  // A CPU conversion of the frame's own pixels, not a GPU readback.
  [[nodiscard]] std::vector<std::uint8_t> srgb_rgba8() const;
  [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
  [[nodiscard]] std::uint32_t height() const noexcept { return height_; }

 private:
  struct Image;
  core::Uuid artboard_;
  core::Rect rect_{};
  std::uint32_t width_{}, height_{};
  std::unique_ptr<Image> image_;
};

}  // namespace vecto::renderer
