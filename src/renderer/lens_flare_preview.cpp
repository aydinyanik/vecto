#include "lens_flare_preview.hpp"
#include "output_context.hpp"
#include "skia_lens_flare.hpp"
#include "skia_offscreen_gpu.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>

// Lens Flare previews (look and element thumbnails, the Lens Designer) draw through
// the production flare stage on a private GPU context, never on the CPU raster
// pipeline: the flare's SkSL is far too heavy for it (slow, and it aborted inside
// Skia's raster pipeline). One small device serves every preview; calls from any
// thread take its lock for one frame. The readback of the finished 8-bit sRGB
// pixels is the preview's purpose (Qt shows the image), at most 960 px on the long
// edge; the plate is decoded and the result encoded on the GPU.
namespace vecto::renderer {
namespace {
// The shared preview device: created on first use; a failed creation is remembered
// so a machine without a GPU device shows no flare previews instead of retrying.
struct PreviewDevice final {
  OffscreenGpu gpu;
  bool failed{};
  ~PreviewDevice() {
    const std::lock_guard lock(gpu.mutex);
    if (gpu.context) gpu.context->flushAndSubmit(GrSyncCpu::kYes);
  }
};

PreviewDevice& preview_device() {
  static PreviewDevice device;
  return device;
}

// The flare over a plate the caller draws, read back as RGBA8 sRGB (opaque).
std::vector<std::uint8_t> draw_and_read(const core::LensFlareSettings& settings, core::EvaluatedLensFlare flare,
                                        core::Rect frame, int width, int height,
                                        const std::function<void(SkCanvas&)>& plate) {
  std::vector<std::uint8_t> result;
  auto& device = preview_device();
  const std::lock_guard lock(device.gpu.mutex);
  if (!device.gpu.context && !device.failed) {
    device.gpu.context = make_output_context();
    device.failed = !device.gpu.context;
    if (device.gpu.context) device.gpu.context->setResourceCacheLimit(std::size_t(64) << 20);
  }
  auto* context = device.gpu.context.get();
  if (!context || std::max(width, height) > context->maxRenderTargetSize()) return result;
  const RenderCacheScope caches(device.gpu.caches, context);
  auto surface = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes, working_info(width, height));
  if (!surface) return result;
  plate(*surface->getCanvas());
  const auto plate_image = surface->makeImageSnapshot();
  core::EvaluatedEffect effect;
  effect.type = core::EffectType::lens_flare;
  effect.enabled = true;
  effect.blend_mode = core::BlendMode::normal;
  effect.lens_flare = settings;
  effect.lens_flare.show = core::LensFlareShow::image_and_flare;
  effect.lens_flare_render.data = std::make_shared<const core::EvaluatedLensFlare>(std::move(flare));
  SceneDrawMetrics metrics;
  if (!detail::draw_lens_flare_stage(*surface, effect, frame, double(width) / frame.width,
          core::EvaluationQuality::preview, nullptr, plate_image, metrics))
    return result;
  // Encode to sRGB on the GPU into an 8-bit target, so the readback is small and the
  // CPU does no per-pixel work.
  const auto encoded_info = SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  auto encoded = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes, encoded_info);
  if (!encoded) return result;
  SkPaint encode;
  encode.setBlendMode(SkBlendMode::kSrc);
  encode.setColorFilter(SkColorFilters::LinearToSRGBGamma());
  encoded->getCanvas()->drawImage(surface->makeImageSnapshot(), 0, 0, SkSamplingOptions(), &encode);
  result.resize(std::size_t(width) * std::size_t(height) * 4);
  if (!encoded->readPixels(encoded_info, result.data(), std::size_t(width) * 4, 0, 0)) result.clear();
  return result;
}
} // namespace

std::vector<std::uint8_t> render_lens_flare_preview(const core::LensFlareSettings& settings, int width, int height,
                                                    core::Color plate) {
  if (width <= 0 || height <= 0) return {};
  const core::Rect frame{0, 0, 1920, 1080};
  // A plain plate has nothing bright to reflect, so an Image Ghost's thumbnail gets a lamp at
  // the light and a bright strip light above it, as a scene would have.
  const bool reflects = std::ranges::any_of(settings.elements, [](const core::LensFlareElement& element) {
    return element.enabled && element.kind == core::LensFlareElementKind::image_ghost;
  });
  return draw_and_read(settings, core::layout_lens_flare(settings, {frame.width * .3, frame.height * .3}, frame), frame,
                       width, height, [&](SkCanvas& canvas) {
                         canvas.clear(working_color(plate));
                         if (!reflects) return;
                         SkPaint lamp;
                         lamp.setAntiAlias(true);
                         lamp.setColor4f({1.6f, 1.55f, 1.45f, 1.f});
                         const float w = float(width), h = float(height);
                         canvas.drawRoundRect(SkRect::MakeLTRB(.2f * w, .13f * h, .6f * w, .16f * h), .01f * h, .01f * h, lamp);
                         canvas.drawCircle(.3f * w, .3f * h, .025f * h, lamp);
                       });
}

std::vector<std::uint8_t> render_lens_flare_view(const core::LensFlareSettings& settings, core::Rect frame,
    core::Point light, double seconds, const std::vector<std::uint8_t>& background, int width, int height) {
  if (width <= 0 || height <= 0 || frame.width <= 0 || frame.height <= 0 ||
      background.size() != std::size_t(width) * std::size_t(height) * 4)
    return {};
  // The sRGB background, decoded to linear light (the working space) on the GPU.
  const SkPixmap pixmap(SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kOpaque_SkAlphaType),
                        background.data(), std::size_t(width) * 4);
  const auto image = SkImages::RasterFromPixmap(pixmap, nullptr, nullptr);
  return draw_and_read(settings, core::layout_lens_flare(settings, light, frame, seconds), frame, width, height,
                       [&](SkCanvas& canvas) {
                         SkPaint paint;
                         paint.setBlendMode(SkBlendMode::kSrc);
                         paint.setColorFilter(SkColorFilters::SRGBToLinearGamma());
                         canvas.drawImage(image, 0, 0, SkSamplingOptions(), &paint);
                       });
}
} // namespace vecto::renderer
