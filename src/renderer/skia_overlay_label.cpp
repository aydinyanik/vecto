// Text labels on the canvas overlay (OverlayLabelImage): the UI renders them, Skia
// only draws the immutable image, so its texture uploads once.
#include "skia_scene_draw.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"

namespace vecto::renderer {

struct OverlayLabelImage::Data final {
  std::int32_t width{}, height{};
  sk_sp<SkImage> image;
};

OverlayLabelImage::OverlayLabelImage(std::int32_t width, std::int32_t height, std::vector<std::uint8_t> bgra) {
  auto data = std::make_shared<Data>();
  if (width > 0 && height > 0 && bgra.size() == std::size_t(width) * std::size_t(height) * 4) {
    data->width = width;
    data->height = height;
    const auto info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    data->image = SkImages::RasterFromData(info, SkData::MakeWithCopy(bgra.data(), bgra.size()), std::size_t(width) * 4);
  }
  data_ = std::move(data);
}

void OverlayLabelImage::draw(SkCanvas& canvas, float x, float y) const {
  if (data_->image) canvas.drawImage(data_->image, x, y);
}

std::int32_t OverlayLabelImage::width() const noexcept { return data_->width; }
std::int32_t OverlayLabelImage::height() const noexcept { return data_->height; }

}  // namespace vecto::renderer
