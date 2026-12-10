#include "skia_fx_bake.hpp"

#include "vecto/core/fx_graph_compile.hpp"
#include "output_context.hpp"
#include "skia_effect_bounds.hpp"
#include "skia_offscreen_gpu.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/image_intent.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>

namespace vecto::renderer::detail {
namespace {
// Each render thread owns its GPU context, so its uploads stay on that thread.
struct Upload final { const GrRecordingContext* context{}; core::FxBakeHandle handle; sk_sp<SkImage> image; };
thread_local std::deque<Upload> uploads;

sk_sp<SkImage> bake_image(SkSurface& surface, const core::FxBakeHandle& handle, SceneDrawMetrics& metrics) {
  auto* context = surface.recordingContext();
  for (const auto& upload : uploads)
    if (upload.context == context && upload.handle == handle) return upload.image;
  const auto pixels = core::FxBakeStore::instance().load(handle);
  if (!pixels) return {};
  // The raster keeps the stored pixels alive until the texture owns its copy.
  auto data = SkData::MakeWithProc(pixels->bytes.data(), pixels->bytes.size(),
      [](const void*, void* owner) { delete static_cast<std::shared_ptr<const core::FxBakedFrame>*>(owner); },
      new std::shared_ptr<const core::FxBakedFrame>(pixels));
  auto image = SkImages::RasterFromData(working_info(int(pixels->width), int(pixels->height)), std::move(data), pixels->row_bytes);
  if (!image) return {};
  if (auto* direct = context ? context->asDirectContext() : nullptr) {
    if (auto texture = SkImages::TextureFromImage(direct, image, skgpu::Mipmapped::kYes, skgpu::Budgeted::kYes))
      image = std::move(texture);
    ++metrics.image_uploads; metrics.image_upload_bytes += pixels->bytes.size();
  }
  uploads.push_front({context, handle, image});
  if (uploads.size() > 2) uploads.pop_back();
  return image;
}
}  // namespace

bool draw_fx_bake_stage(SkSurface& current, const core::FxBakeHandle& handle, core::Rect bounds,
                        double raster_scale, SceneDrawMetrics& metrics) {
  const auto image = bake_image(current, handle, metrics);
  if (!image) return false;
  auto& canvas = *current.getCanvas();
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.resetMatrix();
  canvas.clear(SK_ColorTRANSPARENT);
  const auto& b = handle.bounds;
  const auto destination = SkRect::MakeXYWH(float((b.x - bounds.x) * raster_scale), float((b.y - bounds.y) * raster_scale),
                                            float(b.width * raster_scale), float(b.height * raster_scale));
  // Pixel-aligned at the stored density: an exact copy. Otherwise filtered like any image.
  const bool exact = std::abs(raster_scale - handle.scale) < 1e-9 &&
      std::abs(destination.x() - std::round(destination.x())) < 1e-4 && std::abs(destination.y() - std::round(destination.y())) < 1e-4;
  const auto sampling = exact ? SkSamplingOptions{} : SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear);
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
  canvas.drawImageRect(image, SkRect::MakeIWH(image->width(), image->height()), destination, sampling, &paint,
                       SkCanvas::kStrict_SrcRectConstraint);
  ++metrics.draw_calls;
  return true;
}
}  // namespace vecto::renderer::detail

namespace vecto::renderer {
namespace {
constexpr double maximum_pixels = 64.0 * 1024 * 1024;

// The stack above the Baker, without the owner's output masks (they follow the whole
// stack, after the Baker, in the live render as well). A Baker inside an FX Graph stores the
// image wired into it (docs/features/fx-graph.md, section 17): the graph's part feeding it.
std::optional<core::DrawItem> upstream_item(const core::DrawItem& item, const core::Uuid& baker) {
  auto styles = item.style_program.view();
  for (std::size_t s = 0; s < styles.size(); ++s) {
    const auto found = std::ranges::find(styles[s].effects, baker, &core::EvaluatedEffect::effect);
    if (found == styles[s].effects.end()) continue;
    if (found->type != core::EffectType::fx_baker || (found->group && !found->fx_graph_input)) return std::nullopt;
    const auto member = *found;
    const auto index = found - styles[s].effects.begin();
    styles.resize(s + 1);
    auto& effects = styles.back().effects;
    const auto graph = core::cut_fx_graph_at_input(effects, effects.begin() + index, member);
    for (auto& style : styles)
      std::erase_if(style.effects, [&](const core::EvaluatedEffect& effect) {
        if (effect.type != core::EffectType::mask) return false;
        // The cut graph's Output is the Baker's input: the graph's own masks come after it.
        return core::mask_targets(effect.mask.target, core::MaskTarget::object) ||
            (graph && effect.mask_target == *graph && effect.mask.placement != core::MaskPlacement::input);
      });
    auto result = item;
    result.style_program = std::move(styles);
    return result;
  }
  return std::nullopt;
}
}  // namespace

double fx_bake_source_scale(const core::DrawItem& item, double fallback) noexcept {
  const auto& pixels = item.image_pixels;
  if (pixels && pixels->width && pixels->height && item.local_bounds.width > 0 && item.local_bounds.height > 0)
    return std::max(pixels->width / item.local_bounds.width, pixels->height / item.local_bounds.height);
  return fallback;
}

struct FxBakeRenderer::Impl final { OffscreenGpu gpu; };
FxBakeRenderer::FxBakeRenderer() : impl_(std::make_unique<Impl>()) {}
FxBakeRenderer::~FxBakeRenderer() {
  detail::uploads.clear();
  if (impl_->gpu.context) impl_->gpu.context->flushAndSubmit(GrSyncCpu::kYes);
}

std::optional<core::FxBakedFrame> FxBakeRenderer::capture(const core::DrawItem& item, const core::Uuid& baker,
                                                          double scale, std::stop_token stop) {
  const auto upstream = upstream_item(item, baker);
  if (!upstream || !(scale > 0) || stop.stop_requested()) return std::nullopt;
  auto& context = impl_->gpu.context;
  if (!context) context = make_output_context();
  if (!context) return std::nullopt;
  const RenderCacheScope caches(impl_->gpu.caches, context.get());
  auto bounds = detail::local_effect_bounds(*upstream);
  const double width = std::ceil(bounds.width * scale), height = std::ceil(bounds.height * scale);
  if (!std::isfinite(width * height) || width < 1 || height < 1 || width * height > maximum_pixels ||
      std::max(width, height) > context->maxRenderTargetSize()) return std::nullopt;
  // Whole pixels at exactly `scale`: the stored bounds grow to the pixel grid.
  bounds.width = width / scale; bounds.height = height / scale;
  auto surface = SkSurfaces::RenderTarget(context.get(), skgpu::Budgeted::kYes, working_info(int(width), int(height)));
  if (!surface) return std::nullopt;
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(float(scale), float(scale));
  canvas.translate(float(-bounds.x), float(-bounds.y));
  SceneDrawMetrics metrics;
  if (!detail::draw_live_effect_item(canvas, *upstream, core::EvaluationQuality::final, metrics, true)) return std::nullopt;
  if (metrics.effect_surface_failures || metrics.image_surface_failures || stop.stop_requested()) return std::nullopt;
  core::FxBakedFrame result;
  result.width = std::uint32_t(width); result.height = std::uint32_t(height); result.row_bytes = result.width * 8;
  result.bounds = bounds; result.scale = scale;
  result.bytes.resize(std::size_t(result.row_bytes) * result.height);
  if (!surface->readPixels(SkPixmap(working_info(int(width), int(height)), result.bytes.data(), result.row_bytes), 0, 0))
    return std::nullopt;
  return result;
}
}  // namespace vecto::renderer
