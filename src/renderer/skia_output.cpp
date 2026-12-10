#include "vecto/core/interaction_trace.hpp"
#include "skia_output.hpp"
#include "vecto/core/output_pixel_grid.hpp"
#include "skia_layer_3d_draw.hpp"
#include "vecto/application/output_limits.hpp"
#include <algorithm>
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "skia_compositing_precision.hpp"
#include "vecto/color/processor.hpp"
#include "output_context.hpp"
#include "include/core/SkSurface.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "vecto/core/paint_layer.hpp"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <chrono>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace vecto::renderer {
namespace {
const std::array<std::uint16_t,65536>& video_transfer() {
  // Final composition already lives in F16. Cache the bundled, channel-separable
  // OCIO sRGB transfer for every possible finite half value, not an interpolated
  // approximation. This avoids an additional nonlinear F16 surface (which would
  // discard delivery precision) and millions of identical CPU power functions.
  static const auto table=[] {
    std::array<std::uint16_t,65536> result{};
    std::vector<color::Pixel> pixels(result.size());
    for(std::size_t i=0;i<pixels.size();++i) {
      const float value=(i&0x7c00)==0x7c00 ? 0 : core::paint_half_to_float(static_cast<std::uint16_t>(i));
      pixels[i]={value,value,value,1};
    }
    color::Processor(color::Direction::working_to_srgb).apply(pixels);
    for(std::size_t i=0;i<result.size();++i)
      result[i]=static_cast<std::uint16_t>(std::lround(std::clamp(pixels[i][0],0.F,1.F)*65535.F));
    return result;
  }();
  return table;
}
void read_output(SkSurface& surface, OutputPixels& result,
    const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume,
    std::stop_token stop, const core::ResourceBudget* budget = nullptr) {
  const auto check=[&] {if(stop.stop_requested()) throw std::runtime_error("Render cancelled");};
  const auto width=result.width,height=result.height;
  const auto rows=std::min(height,application::output_strip_rows(width));
  auto charge = budget ? budget->reserve(std::size_t(width)*rows*sizeof(std::array<float,4>), "GPU readback strip")
                       : core::ResourceBudget::Lease{};
  std::vector<std::array<float,4>> strip(std::size_t(width)*rows);
  for(std::uint32_t y=0;y<height;y+=rows) {
    check();
    const auto count=std::min(rows,height-y);
    const auto started=std::chrono::steady_clock::now();
    const auto info=SkImageInfo::Make(width,count,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
    // Composition stays on one surface; only readback/encoding is partitioned.
    if(!surface.readPixels(SkPixmap(info,strip.data(),width*sizeof(strip.front())),0,int(y)))
      throw std::runtime_error("GPU output strip readback failed");
    result.readback_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    check(); consume(y,std::span<const std::array<float,4>>(strip.data(),std::size_t(width)*count));
  }
}
// Matte the working frame in linear space, then deliver sRGB RGBA16 strips.
void stream_video(SkSurface& output,OutputPixels& result,core::Color matte,
    const std::function<void(std::uint32_t,std::span<const std::array<std::uint16_t,4>>)>& consume,
    std::stop_token stop) {
  const auto check=[&] {if(stop.stop_requested()) throw std::runtime_error("Render cancelled");};
  const auto width=result.width,height=result.height;
  SkPaint background; set_working_color(background,matte); background.setBlendMode(SkBlendMode::kDstOver);
  output.getCanvas()->drawPaint(background);
  const auto& transfer=video_transfer();
  const auto rows=std::min(height,application::output_strip_rows(width));
  const auto info=working_info(width,rows);
  std::vector<std::array<std::uint16_t,4>> strip(std::size_t(width)*rows);
  for(std::uint32_t y=0;y<height;y+=rows) {
    check();
    const auto started=std::chrono::steady_clock::now();
    const auto count=std::min(rows,height-y);
    if(!output.readPixels(SkPixmap(info.makeWH(width,count),strip.data(),width*sizeof(strip.front())),0,static_cast<int>(y)))
      throw std::runtime_error("GPU video strip readback failed");
    const auto delivered=std::span<std::array<std::uint16_t,4>>(strip.data(),std::size_t(width)*count);
    for(auto& pixel:delivered) {
      if(pixel[3]!=0x3c00 /* half 1.0 */ || (pixel[0]&0x7c00)==0x7c00 || (pixel[1]&0x7c00)==0x7c00 || (pixel[2]&0x7c00)==0x7c00)
        throw std::runtime_error("Invalid or non-opaque pixel in AV1 frame");
      pixel={transfer[pixel[0]],transfer[pixel[1]],transfer[pixel[2]],65535};
    }
    result.readback_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    check(); consume(y,delivered);
  }
}
}
struct OutputRenderer::Impl final {
  std::optional<core::ResourceBudget> budget;
  sk_sp<GrDirectContext> context;
  RenderCaches caches;  // Resources of `context`; bound while this renderer draws.
  std::optional<bool> cached_antialias;  // Anti-aliasing of the rasters in `caches`.
  explicit Impl(const core::ResourceBudget* value) : budget(value ? std::optional(*value) : std::nullopt) {}
  const core::ResourceBudget* memory() const { return budget ? &*budget : nullptr; }
  sk_sp<SkSurface> surface(std::uint32_t width,std::uint32_t height,const core::EvaluatedScene* scene=nullptr) {
    if (!context) context = make_output_context(8U * 1024 * 1024, memory());
    if (!context) throw std::runtime_error("Hardware Ganesh output device unavailable");
    // The document's Compositing Precision; cached F16 frames and helper surfaces stay F16.
    const auto info=working_info(width,height).makeColorType(
        scene ? target_color_type(*scene,context.get()) : kRGBA_F16_SkColorType);
    auto result=SkSurfaces::RenderTarget(context.get(),skgpu::Budgeted::kYes,info);
    if (!result) throw std::runtime_error("GPU output surface allocation failed; reduce size");
    return result;
  }
  std::pair<sk_sp<SkSurface>,OutputPixels> draw(const core::EvaluatedScene& scene,
      std::uint32_t width,std::uint32_t height,double scale,std::stop_token stop,core::Point origin,
      const Layer3DDrawProvider* layers, bool any_quality=false, bool enlarge=true) {
    if(stop.stop_requested()) throw std::runtime_error("Render cancelled");
    // Upscale (OUTPUT-005): draw the rendered grid, then enlarge it by whole pixels.
    const auto upscale=scene.pixel_grid ? std::max<std::uint32_t>(scene.pixel_grid->upscale,1) : 1U;
    if(enlarge && upscale>1) {
      if(width%upscale || height%upscale) throw std::runtime_error("Upscaled output size is not a whole multiple");
      auto [rendered,result]=draw(scene,width/upscale,height/upscale,scale/upscale,stop,origin,layers,any_quality,false);
      auto frame=surface(width,height,&scene);
      SkPaint copy;
      copy.setBlendMode(SkBlendMode::kSrc);
      frame->getCanvas()->drawImageRect(rendered->makeImageSnapshot(),SkRect::MakeIWH(int(width),int(height)),
          SkSamplingOptions(SkFilterMode::kNearest),&copy);
      result.width=width; result.height=height;
      return {std::move(frame),std::move(result)};
    }
    // Cached rasters of one anti-aliasing mode never serve the other.
    const bool antialias=!scene.pixel_grid || scene.pixel_grid->antialiasing;
    if(cached_antialias && *cached_antialias!=antialias) {
      core::interaction_trace("OUTPUT_CACHES_CLEARED", "reason=antialias");
      caches.clear();
    }
    cached_antialias=antialias;
    const RenderCacheScope bound(caches);
    if(!width || !height || width>application::maximum_output_axis || height>application::maximum_output_axis ||
        std::uint64_t(width)*height>application::maximum_output_pixels ||
        !std::isfinite(scale) || scale<=0 || scene.artboards.size()!=1 || (!any_quality && scene.quality!=core::EvaluationQuality::final))
      throw std::runtime_error("Invalid or over-budget Final output surface");
    auto frame=surface(width,height,&scene);
    const core::CanvasProjection grid{scale,{-origin.x*scale,-origin.y*scale},1};
    SceneDrawOverrides overrides;overrides.layers_3d=layers;
    const auto metrics=draw_evaluated_scene(*frame->getCanvas(),scene,width,height,
        {},width,height,1,nullptr,nullptr,nullptr,false,&grid,&overrides);
    if(has_quality_failures(metrics))
      throw std::runtime_error("Final output required a renderer fallback or reduced-resolution effect; reduce size or repair artwork");
    OutputPixels result{{},width,height,{},metrics.duration_ms,0};
    result.image_uploads=metrics.image_uploads; result.image_cache_hits=metrics.image_cache_hits;
    return {std::move(frame),std::move(result)};
  }
  // A cached working frame on a fresh output surface: the same F16 bits draw() left.
  std::pair<sk_sp<SkSurface>,OutputPixels> restore(const core::PlaybackPixels& pixels) {
    if(!pixels.width || !pixels.height || pixels.row_bytes<pixels.width*8 ||
        pixels.bytes.size()<std::size_t(pixels.row_bytes)*pixels.height)
      throw std::runtime_error("Invalid cached output frame");
    auto frame=surface(pixels.width,pixels.height);
    frame->writePixels(SkPixmap(working_info(pixels.width,pixels.height),pixels.bytes.data(),pixels.row_bytes),0,0);
    return {std::move(frame),OutputPixels{{},pixels.width,pixels.height,{},0,0}};
  }
  ~Impl() {
    if (!context) return;
    // Drop cached device references before retiring Ganesh.
    caches.clear();
    context->releaseResourcesAndAbandonContext();
  }
};
OutputRenderer::OutputRenderer(const core::ResourceBudget* budget) : impl_(std::make_unique<Impl>(budget)) {}
OutputRenderer::~OutputRenderer() = default;
sk_sp<SkSurface> OutputRenderer::layer_surface(std::uint32_t width,std::uint32_t height) {
  return impl_->surface(width,height);
}
OutputPixels OutputRenderer::render(const core::EvaluatedScene& scene, std::uint32_t width,
                           std::uint32_t height, double scale, std::stop_token stop, core::Point origin,
                           const Layer3DDrawProvider* layers) {
  if(!width || !height || std::uint64_t(width)*height>16ULL*1024*1024)
    throw std::runtime_error("Full-frame F32 output exceeds its memory limit; use streamed output");
  auto charge = impl_->budget ? impl_->budget->reserve(std::size_t(width)*height*sizeof(std::array<float,4>),
                                                      "output F32 pixels") : core::ResourceBudget::Lease{};
  std::vector<std::array<float,4>> rgba;
  auto result=render_rows(scene,width,height,scale,[&](std::uint32_t y,auto pixels) {
    if(rgba.empty()) rgba.resize(std::size_t(width)*height);
    std::copy(pixels.begin(),pixels.end(),rgba.begin()+std::size_t(y)*width);
  },stop,origin,layers);
  result.rgba=std::move(rgba); result.memory=std::move(charge); return result;
}
OutputPixels OutputRenderer::render_fill(const core::DrawItem& item,
    const core::EvaluatedAppearanceEntry& entry,core::Rect region,double scale,std::stop_token stop) {
  const auto check=[&] {if(stop.stop_requested()) throw std::runtime_error("Render cancelled");};
  check();
  const double w=std::ceil(region.width*scale),h=std::ceil(region.height*scale);
  if(entry.kind!=core::AppearanceEntryKind::fill || !item.path || !std::isfinite(scale) || scale<=0 ||
      !std::isfinite(region.x) || !std::isfinite(region.y) || !std::isfinite(w*h) || w<1 || h<1 ||
      w>application::maximum_output_axis || h>application::maximum_output_axis || w*h>16.*1024*1024)
    throw std::runtime_error("Invalid or over-budget SVG fill surface; reduce Raster scale");
  const auto width=static_cast<std::uint32_t>(w),height=static_cast<std::uint32_t>(h);
  auto surface=impl_->surface(width,height);
  const RenderCacheScope bound(impl_->caches);
  auto& canvas=*surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(static_cast<SkScalar>(scale),static_cast<SkScalar>(scale));
  canvas.translate(static_cast<SkScalar>(-region.x),static_cast<SkScalar>(-region.y));
  const auto started=std::chrono::steady_clock::now();
  SkPaint paint;
  SceneDrawMetrics metrics;
  detail::apply_material_paint(entry,item,canvas,paint,core::EvaluationQuality::final,metrics);
  if(!detail::draw_material_parameter_mesh(canvas,entry.material_mesh.get(),{},paint,metrics))
    canvas.drawPaint(paint);
  if(metrics.material_mapping_fallbacks)
    throw std::runtime_error("SVG fill required a material-mapping fallback");
  check();
  OutputPixels result{{},width,height,{},std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count(),0};
  result.rgba.resize(std::size_t(width)*height);
  read_output(*surface,result,[&](std::uint32_t y,auto pixels) {
    std::copy(pixels.begin(),pixels.end(),result.rgba.begin()+std::size_t(y)*width);
  },stop);
  impl_->context->getResourceCacheUsage(nullptr,&result.gpu_cache_bytes);
  check(); return result;
}
OutputPixels OutputRenderer::render_artwork(const core::EvaluatedScene& scene, std::uint32_t width,
    std::uint32_t height, core::Point origin, double scale, bool transparent_boards,
    const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume, std::stop_token stop, core::AffineTransform artwork_from_world) {
  const auto check=[&] {if(stop.stop_requested()) throw std::runtime_error("Render cancelled");};
  check();
  if(!width || !height || width>application::maximum_output_axis || height>application::maximum_output_axis ||
      std::uint64_t(width)*height>application::maximum_output_pixels || !(scale>0) || !std::isfinite(scale) ||
      !std::isfinite(origin.x) || !std::isfinite(origin.y) || !consume)
    throw std::runtime_error("Invalid path tracer artwork extent");
  auto surface=impl_->surface(width,height);
  const RenderCacheScope bound(impl_->caches);
  const auto started=std::chrono::steady_clock::now();
  const core::CanvasProjection grid{scale,{-origin.x*scale,-origin.y*scale},1};
  SceneDrawOverrides overrides;
  overrides.full_redraw=true;
  overrides.artwork_from_world=artwork_from_world;
  if(transparent_boards) overrides.artboard_color=core::Color{0,0,0,0};
  surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  const auto metrics=draw_evaluated_scene(*surface->getCanvas(),scene,width,height,{},width,height,1,nullptr,nullptr,nullptr,
                                          false,&grid,&overrides);
  // Interactive branch rasters keep a fallback; Final artwork refuses it like draw().
  if(scene.quality==core::EvaluationQuality::final && has_quality_failures(metrics))
    throw std::runtime_error("Final artwork required a renderer fallback or reduced-resolution effect; reduce size or repair artwork");
  check();
  OutputPixels result{{},width,height,{},std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count(),0};
  read_output(*surface,result,consume,stop,impl_->memory());
  check(); return result;
}
OutputPixels OutputRenderer::render_rows(const core::EvaluatedScene& scene, std::uint32_t width,
    std::uint32_t height, double scale,
    const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume,
    std::stop_token stop, core::Point origin, const Layer3DDrawProvider* layers) {
  const auto check = [&] { if (stop.stop_requested()) throw std::runtime_error("Render cancelled"); };
  check();
  if(!consume) throw std::runtime_error("Missing output row consumer");
  auto [surface,result]=impl_->draw(scene,width,height,scale,stop,origin,layers);
  check();
  read_output(*surface,result,consume,stop,impl_->memory());
  impl_->context->getResourceCacheUsage(nullptr, &result.gpu_cache_bytes);
  check();
  // A structured binding is not implicitly moved on return before C++23.
  return std::move(result);
}
OutputPixels OutputRenderer::render_rows(const core::PlaybackPixels& pixels,
    const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume, std::stop_token stop) {
  if(!consume) throw std::runtime_error("Missing output row consumer");
  auto [surface,result]=impl_->restore(pixels);
  read_output(*surface,result,consume,stop,impl_->memory());
  impl_->context->getResourceCacheUsage(nullptr, &result.gpu_cache_bytes);
  return std::move(result);
}
core::PlaybackPixels OutputRenderer::render_working(const core::EvaluatedScene& scene, std::uint32_t width,
    std::uint32_t height, double scale, std::stop_token stop, core::Point origin, const Layer3DDrawProvider* layers) {
  // Interactive playback caches render their own quality through the same pipeline.
  auto [surface,metrics]=impl_->draw(scene,width,height,scale,stop,origin,layers,true);
  core::PlaybackPixels result{width,height,width*8,{}};
  result.allocate(std::size_t(result.row_bytes)*height);
  if(!surface->readPixels(SkPixmap(working_info(width,height),result.bytes.data(),result.row_bytes),0,0))
    throw std::runtime_error("GPU output frame readback failed");
  if(stop.stop_requested()) throw std::runtime_error("Render cancelled");
  return result;
}
OutputPixels OutputRenderer::render_video_rows(const core::EvaluatedScene& scene,std::uint32_t width,
    std::uint32_t height,double scale,core::Color matte,
    const std::function<void(std::uint32_t,std::span<const std::array<std::uint16_t,4>>)>& consume,
    std::stop_token stop,core::Point origin,const Layer3DDrawProvider* layers) {
  const auto check=[&] {if(stop.stop_requested()) throw std::runtime_error("Render cancelled");};
  if(!consume || !core::valid_color(matte) || matte.alpha!=1)
    throw std::runtime_error("Video output requires an opaque matte and row consumer");
  auto [surface,result]=impl_->draw(scene,width,height,scale,stop,origin,layers);
  check();
  stream_video(*surface,result,matte,consume,stop);
  impl_->context->getResourceCacheUsage(nullptr,&result.gpu_cache_bytes);
  check(); return std::move(result);
}
OutputPixels OutputRenderer::render_video_rows(const core::PlaybackPixels& pixels,core::Color matte,
    const std::function<void(std::uint32_t,std::span<const std::array<std::uint16_t,4>>)>& consume,
    std::stop_token stop) {
  if(!consume || !core::valid_color(matte) || matte.alpha!=1)
    throw std::runtime_error("Video output requires an opaque matte and row consumer");
  auto [surface,result]=impl_->restore(pixels);
  stream_video(*surface,result,matte,consume,stop);
  impl_->context->getResourceCacheUsage(nullptr,&result.gpu_cache_bytes);
  return std::move(result);
}
} // namespace vecto::renderer
