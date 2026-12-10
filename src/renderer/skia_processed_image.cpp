#include "skia_appearance_probe.hpp"
#include "skia_offscreen_gpu.hpp"
#include "skia_refine_matte_segmentation.hpp"
#include "output_context.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/work_pool.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>
#include <mutex>
#include <string>

namespace vecto::renderer {
namespace {
struct ImageKey final {
  core::Uuid document, owner;
  std::uint64_t revision{};
  double frame{};
  core::EvaluationQuality quality{};
  std::shared_ptr<const core::ImagePixels> pixels;
  core::AffineTransform world;
  double scale{};
  std::uint64_t process{};  // RenderedImageRequest::process_key; 0 without processing
  friend bool operator==(const ImageKey&, const ImageKey&) = default;
};
// The same image, whatever processes it.
bool same_image(ImageKey a, const ImageKey& b) {
  a.process=b.process;
  return a==b;
}
core::RenderedImageResult failure(std::string message) {
  core::RenderedImageResult result;
  result.warning=std::move(message);
  return result;
}
struct ImageEntry final {
  ImageKey key;
  core::RenderedImageRequest request;
  core::RenderedImageResult result;
  std::shared_ptr<void> accounting;
  std::uint64_t bytes{};
  bool done{};
};
struct OwnedImage final {
  core::ResourceBudget::Lease memory;
  core::ImagePixels pixels;
};
class ProcessedImages final {
 public:
  ProcessedImages(std::shared_ptr<OffscreenGpu> gpu, std::function<void(const core::Uuid&)> ready)
      : ready_(std::move(ready)), gpu_(std::move(gpu)) {}
  ~ProcessedImages() { work_.wait(); }
  core::RenderedImageResult request(const core::RenderedImageRequest& request) {
    if (!request.source) return failure("Missing processed image source");
    const auto& source=*request.source;
    const ImageKey key{request.document,source.owner,request.revision,request.frame,request.quality,source.image_pixels,source.world_matrix,
        request.scale,request.process ? std::max<std::uint64_t>(request.process_key,1) : 0};
    std::unique_lock lock(mutex_);
    const auto found=std::ranges::find_if(entries_,[&](const auto& entry) { return entry->key==key; });
    std::shared_ptr<ImageEntry> entry;
    if (found!=entries_.end()) { entry=*found; entries_.splice(entries_.begin(),entries_,found); }
    else {
      // At most one active GPU job and seven queued immutable snapshots. Evicted
      // requests are cancelled before drawing, and can never replace a newer key.
      while (entries_.size()>=8) { bytes_-=entries_.back()->bytes; entries_.pop_back(); }
      entry=std::make_shared<ImageEntry>(); entry->key=key; entry->request=request; entry->result.pending=true; entries_.push_front(entry);
      work_.run([this,weak=std::weak_ptr<ImageEntry>(entry)] { complete(weak); });
    }
    // A processed request (Image Trace of a graph image) never holds up a notified caller.
    if (!ready_ || (request.quality==core::EvaluationQuality::final && !request.process)) {
      lock.unlock(); work_.wait(); lock.lock();
    }
    return entry->result;
  }
 private:
  core::RenderedImageResult render(const core::RenderedImageRequest& request) {
    auto& context=gpu_->context;
    if (!context) context=make_output_context(8U * 1024 * 1024, gpu_->memory ? &*gpu_->memory : nullptr);
    if (!context) return failure("Processed image GPU context unavailable");
    const RenderCacheScope scope(gpu_->caches);
    const auto& source=*request.source;
    core::Rect bounds=source.local_bounds;
    for (const auto& style:source.style_program) bounds=core::effect_stack_visual_bounds(bounds,style.effects,{});
    if (bounds.width<=0 || bounds.height<=0) return failure("Processed image bounds are empty");
    const double scale=request.scale>0 ? request.scale : source.image_pixels && source.local_bounds.width>0 && source.local_bounds.height>0 ?
        std::max(source.image_pixels->width/source.local_bounds.width,source.image_pixels->height/source.local_bounds.height) : 1.;
    const double w=std::ceil(bounds.width*scale),h=std::ceil(bounds.height*scale);
    if (!std::isfinite(w*h) || w<1 || h<1 || w*h>16777216 || std::max(w,h)>context->maxRenderTargetSize())
      return failure("Processed Image Trace source exceeds the native raster budget");
    const int width=int(w),height=int(h);
    const auto bytes=std::size_t(width)*height*sizeof(core::HalfPixel);
    auto image_memory=gpu_->memory ? gpu_->memory->reserve(bytes,"processed image pixels") : core::ResourceBudget::Lease{};
    auto readback_memory=gpu_->memory ? gpu_->memory->reserve(bytes,"processed image readback") : core::ResourceBudget::Lease{};
    auto surface=SkSurfaces::RenderTarget(context.get(),skgpu::Budgeted::kYes,working_info(width,height));
    if (!surface) return failure("Processed image GPU surface unavailable");
    auto& canvas=*surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(width/bounds.width),float(height/bounds.height)); canvas.translate(float(-bounds.x),float(-bounds.y));
    SceneDrawMetrics metrics;
    if (!detail::draw_live_effect_item(canvas,source,request.quality,metrics,true) || metrics.effect_surface_failures || metrics.image_surface_failures)
      return failure("Could not render upstream Image Trace effects");
    struct Readback {
      std::unique_ptr<const SkImage::AsyncReadResult> pixels;
    } readback;
    surface->asyncRescaleAndReadPixels(working_info(width,height),SkIRect::MakeWH(width,height),
        SkImage::RescaleGamma::kSrc,SkImage::RescaleMode::kNearest,
        [](void* data,std::unique_ptr<const SkImage::AsyncReadResult> result) {
          static_cast<Readback*>(data)->pixels=std::move(result);
        },&readback);
    // This wait is confined to the shared-pool image preparation job. Ordinary
    // Color Simplify draws never read back, and the desktop receives a pending snapshot.
    context->flushAndSubmit(GrSyncCpu::kYes); context->checkAsyncWorkCompletion();
    if (!readback.pixels) return failure("Processed image GPU readback failed");
    auto owned=std::make_shared<OwnedImage>(); owned->memory=std::move(image_memory);
    auto pixels=std::shared_ptr<core::ImagePixels>(owned,&owned->pixels); pixels->width=width; pixels->height=height;
    pixels->source_width=width; pixels->source_height=height; pixels->half_rgba.resize(std::size_t(width)*height);
    for (int y=0;y<height;++y) std::memcpy(pixels->half_rgba.data()+std::size_t(y)*width,
        static_cast<const std::byte*>(readback.pixels->data(0))+std::size_t(y)*readback.pixels->rowBytes(0),std::size_t(width)*sizeof(core::HalfPixel));
    core::RenderedImageResult result;
    result.pixels=std::move(pixels); result.bounds=bounds;
    return result;
  }
  void complete(const std::weak_ptr<ImageEntry>& weak) {
    std::unique_lock gpu(gpu_->mutex);
    const auto entry=weak.lock();
    if (!entry) return;
    {
      std::lock_guard lock(mutex_);
      if (std::ranges::find(entries_,entry)==entries_.end()) { entry->done=true; entry->result=failure("Superseded processed image request"); return; }
    }
    core::RenderedImageResult result;
    // Another processing of the same image (other settings) reuses its pixels: one render
    // and readback per image.
    {
      std::lock_guard lock(mutex_);
      for (const auto& other:entries_)
        if (other!=entry && other->done && other->result.pixels && same_image(other->key,entry->key)) {
          result.pixels=other->result.pixels; result.bounds=other->result.bounds; break;
        }
    }
    if (!result.pixels) try { result=render(entry->request); } catch (const std::exception& e) { result=failure(e.what()); }
    gpu.unlock(); bool notify{};
    if (entry->request.process && result.pixels) {
      try { result.processed=entry->request.process(*result.pixels,result.bounds); }
      catch (const std::exception& e) { result=failure(e.what()); }
    }
    {
      std::lock_guard lock(mutex_); entry->result=std::move(result); entry->done=true; entry->request.source.reset(); entry->request.process=nullptr;
      if (std::ranges::find(entries_,entry)!=entries_.end()) {
        auto bytes=entry->result.pixels ? entry->result.pixels->half_rgba.size()*sizeof(core::HalfPixel) : 0;
        while (entries_.size()>1 && bytes_+bytes>(128ULL<<20)) {
          auto oldest=std::prev(entries_.end()); if (*oldest==entry) --oldest;
          bytes_-=(*oldest)->bytes; entries_.erase(oldest);
        }
        entry->accounting=core::PlaybackCache::instance().reserve(bytes,false);
        // A processed result (an Image Trace) stays valid without its pixels: they are only kept
        // to process the same image again, and a full playback cache must not undo the trace.
        if (bytes && !entry->accounting && entry->result.processed) { entry->result.pixels.reset(); bytes=0; }
        if (bytes && !entry->accounting) entry->result=failure("Processed image exceeds playback memory budget");
        else { entry->bytes=bytes; bytes_+=bytes; }
        notify=bool(ready_);
      }
    }
    if (notify) ready_(entry->key.owner);
  }
  std::function<void(const core::Uuid&)> ready_;
  std::mutex mutex_;
  std::list<std::shared_ptr<ImageEntry>> entries_;
  std::uint64_t bytes_{};
  std::shared_ptr<OffscreenGpu> gpu_;
  core::WorkGroup work_;
};
}
core::AppearanceProbeRenderer make_appearance_renderer(std::function<void(const core::Uuid&)> ready,
    const core::ResourceBudget* budget) {
  const auto gpu=std::make_shared<OffscreenGpu>(budget);
  const auto images=std::make_shared<ProcessedImages>(gpu,ready);
  core::AppearanceProbeRenderer renderer{[gpu](const core::EvaluatedScene& scene,std::span<const core::Point> points) {
    return sample_appearance_with_effects(scene,points,gpu->memory ? &*gpu->memory : nullptr);
  }};
  renderer.image=[images](const core::RenderedImageRequest& request) { return images->request(request); };
  renderer.refine_matte_segmentation=make_refine_matte_segmentation(gpu,std::move(ready));
  return renderer;
}
}
