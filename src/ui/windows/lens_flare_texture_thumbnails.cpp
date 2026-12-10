#include "lens_flare_texture_thumbnails.hpp"
#include "vecto/core/lens_flare_textures.hpp"
#include <QtGui/QPixmap>
#include <array>

namespace vecto::ui::windows {
QImage lens_flare_optical_thumbnail(std::size_t index) {
  static std::array<QImage, core::kLensFlareOpticalTextures> images;
  if (index >= images.size()) return {};
  auto& image = images[index];
  if (image.isNull()) {
    // The stored sqrt-encoded radiance reads well as display values.
    const auto pixels = core::generate_lens_flare_optical_texture(index, kLensFlareTextureThumbnail);
    if (pixels.channels == 4)
      image = QImage(pixels.bytes.data(), pixels.width, pixels.height, pixels.width * 4, QImage::Format_RGBA8888)
                  .copy();
  }
  return image;
}

QImage lens_flare_surface_thumbnail(core::LensFlareSurface surface) {
  static std::array<QImage, core::kLensFlareSurfaces> images;
  const auto index = std::size_t(surface);
  if (index >= images.size()) return {};
  auto& image = images[index];
  if (image.isNull()) {
    const auto pixels = core::generate_lens_flare_surface_texture(surface, kLensFlareTextureThumbnail);
    if (pixels.channels == 1)
      image = QImage(pixels.bytes.data(), pixels.width, pixels.height, pixels.width, QImage::Format_Grayscale8).copy();
  }
  return image;
}

QIcon lens_flare_optical_icon(std::size_t index) {
  return QIcon(QPixmap::fromImage(lens_flare_optical_thumbnail(index)));
}

QIcon lens_flare_surface_icon(core::LensFlareSurface surface) {
  return QIcon(QPixmap::fromImage(lens_flare_surface_thumbnail(surface)));
}
} // namespace vecto::ui::windows
