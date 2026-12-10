#include "skia_pixel_preview.hpp"

#include "skia_working_color.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"

namespace vecto::renderer {

struct PixelPreviewImage::Image final {
  sk_sp<SkImage> image;
};

PixelPreviewImage::PixelPreviewImage(core::Uuid artboard, core::Rect rect,
                                     std::shared_ptr<const core::PlaybackPixels> pixels)
    : artboard_(artboard), rect_(rect), image_(std::make_unique<Image>()) {
  if (!pixels || !pixels->width || !pixels->height ||
      pixels->bytes.size() < std::size_t(pixels->row_bytes) * pixels->height) return;
  width_ = pixels->width;
  height_ = pixels->height;
  // The image borrows the frame's bytes and keeps the frame alive; the GPU upload
  // happens once, on the first draw, and is reused by every later present.
  auto* holder = new std::shared_ptr<const core::PlaybackPixels>(pixels);
  auto data = SkData::MakeWithProc(pixels->bytes.data(), pixels->bytes.size(),
      [](const void*, void* context) { delete static_cast<std::shared_ptr<const core::PlaybackPixels>*>(context); },
      holder);
  image_->image = SkImages::RasterFromData(
      working_info(static_cast<int>(pixels->width), static_cast<int>(pixels->height)), std::move(data),
      pixels->row_bytes);
}

std::shared_ptr<const PixelPreviewImage> PixelPreviewImage::from_linear(core::Uuid artboard, core::Rect rect,
    std::uint32_t width, std::uint32_t height, std::span<const std::array<float, 4>> rgba) {
  auto pixels = std::make_shared<core::PlaybackPixels>();
  if (width && height && rgba.size() == std::size_t(width) * height) {
    const auto w = static_cast<int>(width), h = static_cast<int>(height);
    const auto source_info = SkImageInfo::Make(w, h, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
    const SkPixmap source(source_info, rgba.data(), std::size_t(width) * sizeof(rgba[0]));
    pixels->width = width;
    pixels->height = height;
    pixels->row_bytes = width * 8;
    pixels->allocate(std::size_t(pixels->row_bytes) * height);
    if (!source.readPixels(working_info(w, h), pixels->bytes.data(), pixels->row_bytes)) pixels->width = 0;
  }
  return std::make_shared<const PixelPreviewImage>(artboard, rect, std::move(pixels));
}

PixelPreviewImage::~PixelPreviewImage() = default;

bool PixelPreviewImage::valid() const noexcept {
  return image_ && image_->image;
}

void PixelPreviewImage::draw(SkCanvas& canvas) const {
  if (!valid()) return;
  const auto destination = SkRect::MakeXYWH(static_cast<float>(rect_.x), static_cast<float>(rect_.y),
                                            static_cast<float>(rect_.width), static_cast<float>(rect_.height));
  canvas.drawImageRect(image_->image, destination, SkSamplingOptions(SkFilterMode::kNearest), nullptr);
}

std::vector<std::uint8_t> PixelPreviewImage::srgb_rgba8() const {
  if (!valid()) return {};
  const auto info = SkImageInfo::Make(static_cast<int>(width_), static_cast<int>(height_), kRGBA_8888_SkColorType,
                                      kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
  std::vector<std::uint8_t> rows(std::size_t(width_) * height_ * 4);
  // Working pixels are untagged linear sRGB; tag them so Skia encodes the sRGB curve.
  const auto linear = image_->image->reinterpretColorSpace(SkColorSpace::MakeSRGBLinear());
  if (!linear || !linear->readPixels(nullptr, info, rows.data(), std::size_t(width_) * 4, 0, 0)) return {};
  return rows;
}

}  // namespace vecto::renderer
