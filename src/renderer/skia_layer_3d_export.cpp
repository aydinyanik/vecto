#include "skia_layer_3d_export.hpp"
#include "solid/render/scene.hpp"
#include "solid/render/external_artwork.hpp"
#include "linux/solid_vulkan_interop.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include <stdexcept>

namespace vecto::renderer {
std::shared_ptr<const solid::CanvasTexture> export_layer_3d_prefix(const sk_sp<SkImage>& image,
    core::RenderingSpace space,const std::array<unsigned char,16>& device) {
  std::string error;
  auto exported=linux_platform::render_exported_artwork(image->width(),image->height(),[&](SkCanvas& canvas) {
    SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
    paint.setShader(image->makeRawShader(SkSamplingOptions(SkFilterMode::kNearest)));
    canvas.drawRect(SkRect::MakeIWH(image->width(),image->height()),paint);
  },error);
  if (!exported) throw std::runtime_error("3D Layer prefix export failed: "+error);
  auto external=std::make_shared<solid::ExternalArtwork>();
  external->memory_fd=exported->image.memory_fd;external->bytes=exported->image.bytes;
  external->dedicated=exported->image.dedicated;external->ready_fd=exported->ready_fd;
  external->width=exported->image.width;external->height=exported->image.height;
  external->device_uuid=device;external->signed_prefix=true;
  auto texture=std::make_shared<solid::CanvasTexture>();texture->rendering_space=space;
  texture->width=external->width;texture->height=external->height;texture->external=std::move(external);
  return texture;
}
}
