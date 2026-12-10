#ifdef VECTO_GLTF_CANVAS
#include "gltf/canvas_service.hpp"
#endif
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/cryptomatte.hpp"
#include "skia_cryptomatte.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_raster_warp_draw.hpp"
#include "skia_working_color.hpp"
#include "skia_video_image.hpp"
#include "skia_video_retime.hpp"
#include "vecto/core/perspective.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <chrono>
#include <iterator>
#include <list>
#include "skia_image_draw.hpp"
#include <unordered_map>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
struct ImageSamplingState final { unsigned depth{}; bool preview_images{}; };
ImageSamplingScope::ImageSamplingScope(bool preview_images)
    : state_(&render_caches().get<ImageSamplingState>()) {
  if (!state_->depth++) state_->preview_images = preview_images;
}
ImageSamplingScope::~ImageSamplingScope() {
  if (!--state_->depth) state_->preview_images = false;
}
bool image_previews_allowed() { return render_caches().get<ImageSamplingState>().preview_images; }
namespace {
// Keyed by source address and recording context; the weak source rejects a
// reused address.
struct ImageKey {
  const core::ImagePixels* pixels{};
  const void* context{};
  bool operator==(const ImageKey&) const = default;
};
struct ImageKeyHash {
  std::size_t operator()(const ImageKey& key) const noexcept {
    return std::hash<const void*>{}(key.pixels) ^ (std::hash<const void*>{}(key.context) * 0x9e3779b97f4a7c15ULL);
  }
};
using ImageRecency = std::list<ImageKey>;  // most recently used first
struct ResidentImage {
  std::weak_ptr<const core::ImagePixels> source;
  sk_sp<SkImage> image;    // complete, mipmapped on GPU
  sk_sp<SkImage> preview;  // drawn while the full image uploads
  sk_sp<SkSurface> upload; // mipmapped target receiving bands until complete
  std::uint32_t uploaded_rows{};
  std::size_t bytes{};
  ImageRecency::iterator position;
  bool live{};  // drawn by a live presentation (ProgressiveDrawScope)
  std::uint64_t working_set{};  // the working set that last used it
  std::uint64_t band_draw{};  // the scene draw that last uploaded a band of it
};
struct ImageCache {
  std::unordered_map<ImageKey, ResidentImage, ImageKeyHash> entries;
  ImageRecency recency;
  std::size_t bytes{};
  std::uint64_t draw{};  // scene draws, counted by prune_image_cache
  // Images protected from eviction: one scene draw's, or one temporal source frame's.
  std::uint64_t working_set{};
  std::uint64_t band_draw{};  // the scene draw that last uploaded any band
  void erase(std::unordered_map<ImageKey, ResidentImage, ImageKeyHash>::iterator entry) {
    bytes -= entry->second.bytes;
    recency.erase(entry->second.position);
    entries.erase(entry);
  }
};
ImageCache& image_cache() { return render_caches().get<ImageCache>(); }

// A band per progressive frame keeps the UI thread's upload copy bounded.
constexpr std::size_t kImageUploadBandBytes = 8U * 1024U * 1024U;

// Zero-copy raster view of half-float pixels; the image keeps them alive.
sk_sp<SkImage> half_raster_image(const std::shared_ptr<const core::ImagePixels>& pixels) {
  const auto info = SkImageInfo::Make(int(pixels->width), int(pixels->height), kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto* owner = new std::shared_ptr<const core::ImagePixels>(pixels);
  auto data = SkData::MakeWithProc(pixels->half_rgba.data(), pixels->half_rgba.size() * sizeof(core::HalfPixel),
      [](const void*, void* context) { delete static_cast<std::shared_ptr<const core::ImagePixels>*>(context); }, owner);
  return SkImages::RasterFromData(info, std::move(data), info.minRowBytes());
}

// A mipmapped render target whose levels Ganesh regenerates on the GPU after
// writes; raster uploads would build the mipmaps on the CPU instead. Resident
// images are bounded by this cache's own budget (512 MiB of pixels), so their
// textures stay outside Ganesh's resource budget: counted there, a full image
// cache keeps Ganesh over its budget, and every released transient resource
// (the staging buffers of the next frame's upload) is then freed at once and
// reallocated from the driver on the UI thread. Released, a texture becomes a
// reusable scratch texture when it fits Ganesh's budget.
sk_sp<SkSurface> mipmapped_target(GrDirectContext* direct, const core::ImagePixels& pixels) {
  return SkSurfaces::RenderTarget(direct, skgpu::Budgeted::kNo, working_info(int(pixels.width), int(pixels.height)),
      0, kTopLeft_GrSurfaceOrigin, nullptr, true);
}

bool upload_band(ResidentImage& entry, const core::ImagePixels& pixels) {
  const auto row_bytes = std::size_t(pixels.width) * sizeof(core::HalfPixel);
  const auto rows = std::min<std::uint32_t>(pixels.height - entry.uploaded_rows,
      std::uint32_t(std::max<std::size_t>(1, kImageUploadBandBytes / row_bytes)));
  const auto info = SkImageInfo::Make(int(pixels.width), int(rows), kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  const auto first = std::size_t(entry.uploaded_rows) * pixels.width;
  const core::HalfPixel* source = nullptr;
  if (const auto* compact = core::compact_pixels(pixels)) {
    // A render pass held at its own channel count expands one band at a time (at most 8 MiB).
    thread_local std::vector<core::HalfPixel> staging;
    staging.resize(std::size_t(rows) * pixels.width);
    compact->expand(first, staging.size(), staging.data());
    source = staging.data();
  } else {
    source = pixels.half_rgba.data() + first;
  }
  if (!entry.upload->getCanvas()->writePixels(info, source, row_bytes, 0, int(entry.uploaded_rows))) return false;
  entry.uploaded_rows += rows;
  return true;
}
}
void clear_image_cache() noexcept { image_cache() = {}; }
void end_image_working_set() { ++image_cache().working_set; }
sk_sp<SkImage> field_source_image(const std::shared_ptr<const core::ImagePixels>& pixels) {
  if (!pixels || !core::has_cpu_pixels(*pixels)) return {};
  auto& cache = image_cache();
  const ImageKey key{pixels.get(), nullptr};
  auto entry = cache.entries.find(key);
  if (entry != cache.entries.end()) {
    if (entry->second.source.lock() == pixels) {
      cache.recency.splice(cache.recency.begin(), cache.recency, entry->second.position);
      return entry->second.image;
    }
    cache.erase(entry);
  }
  const auto rgba = core::rgba_pixels(pixels);  // A compact pass expands once; its image holds the copy.
  const auto bytes = sizeof(core::ImagePixels) + core::image_pixel_bytes(*rgba);
  constexpr std::size_t budget = 512ULL * 1024 * 1024 * 4 / 3;
  auto image = half_raster_image(rgba);
  if (!image || bytes > budget) return image;
  while (cache.bytes + bytes > budget && !cache.recency.empty())
    cache.erase(cache.entries.find(cache.recency.back()));
  cache.recency.push_front(key);
  cache.entries.emplace(key, ResidentImage{pixels, image, {}, {}, 0, bytes, cache.recency.begin()});
  cache.bytes += bytes;
  return image;
}
void prune_image_cache() {
  // Once per frame (top-level scene draw): release uploads of deleted images. Freeing a texture is a driver call, and an edit
  // during a cache fill deletes the fill's decoded frames at once: a live frame frees about a millisecond of
  // them and leaves the rest (still counted in the cache's bytes) to later frames and background draws.
  auto& cache = image_cache();
  ++cache.draw;
  ++cache.working_set;
  const bool live = progressive_draw_active();
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
  for (auto entry = cache.entries.begin(); entry != cache.entries.end();) {
    if (live && std::chrono::steady_clock::now() >= until) break;
    const auto next = std::next(entry);
    if (entry->second.source.expired()) cache.erase(entry);
    entry = next;
  }
}
// Paper Cleanup of a streamed scan (Stage 12a): levels between Ink and Paper in
// encoded sRGB, then with Remove Paper the paper unmixed into transparency in linear
// light, so the result over white reproduces the cleaned scan and lines keep their hue.
sk_sp<SkColorFilter> scan_cleanup_filter(const core::ScanCleanup& cleanup) {
  static const auto effect = [] {
    return SkRuntimeEffect::MakeForColorFilter(SkString(R"(
      uniform float paper;
      uniform float ink;
      uniform float removePaper;
      float3 encode(float3 c) { return mix(c * 12.92, 1.055 * pow(c, float3(1.0 / 2.4)) - 0.055, step(0.0031308, c)); }
      float3 decode(float3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, float3(2.4)), step(0.04045, c)); }
      half4 main(half4 pixel) {
        float a = pixel.a;
        if (a <= 0) return half4(0);
        float3 c = encode(clamp(float3(pixel.rgb) / a, 0.0, 1.0));
        c = decode(clamp((c - ink) / max(paper - ink, 0.001), 0.0, 1.0));
        if (removePaper > 0.5) {
          float k = 1.0 - min(c.r, min(c.g, c.b));
          c = k > 0.0 ? clamp((c - (1.0 - k)) / k, 0.0, 1.0) : float3(0);
          a *= k;
        }
        return half4(half3(c * a), half(a));
      })")).effect;
  }();
  if (!effect) return {};
  SkRuntimeColorFilterBuilder builder(effect);
  builder.uniform("paper") = static_cast<float>(cleanup.paper);
  builder.uniform("ink") = static_cast<float>(cleanup.ink);
  builder.uniform("removePaper") = cleanup.remove_paper ? 1.0F : 0.0F;
  return builder.makeColorFilter();
}
bool draw_linked_image(SkCanvas& canvas, const core::DrawItem& item, SceneDrawMetrics& metrics) {
  if (item.image_key.empty()) return false;
  if (item.perspective_source_item && item.perspective_source_to_world) {
    const auto inverse = core::inverse(item.world_matrix);
    if (!inverse) return false;
    const auto mapping = core::compose(core::projective(*inverse), *item.perspective_source_to_world);
    const auto& h = mapping.coefficients;
    const SkMatrix matrix = SkMatrix::MakeAll(static_cast<float>(h[0]), static_cast<float>(h[1]), static_cast<float>(h[2]),
        static_cast<float>(h[3]), static_cast<float>(h[4]), static_cast<float>(h[5]),
        static_cast<float>(h[6]), static_cast<float>(h[7]), static_cast<float>(h[8]));
    SkAutoCanvasRestore saved(&canvas, true); canvas.concat(matrix);
    return draw_linked_image(canvas, *item.perspective_source_item, metrics);
  }
  const auto rect = SkRect::MakeXYWH(static_cast<float>(item.local_bounds.x),
      static_cast<float>(item.local_bounds.y), static_cast<float>(item.local_bounds.width),
      static_cast<float>(item.local_bounds.height));
  // Reject at the image leaf, not before effect traversal. Filter/mask inputs
  // reach this point on their own processing canvas, including required halos.
  const auto clipped = [&](core::Rect bounds) {
    const auto output = sk_rect(bounds);
    return !output.isEmpty() && output.isFinite() && canvas.quickReject(output);
  };
  if (item.raster_warp ? !item.raster_warp->patches.empty() &&
          std::ranges::all_of(item.raster_warp->patches, [&](const auto& patch) { return clipped(patch.target_bounds); })
      : clipped(item.local_bounds)) return true;
  auto pixels = item.image_pixels;
  if (pixels && pixels->preview && (!pixels->external || core::compact_pixels(*pixels)) && !pixels->source_frame &&
      !item.video_retime && !item.raster_warp && image_previews_allowed() && !rect.isEmpty() && rect.isFinite()) {
    const auto& preview = pixels->preview;
    if (preview->width && preview->height &&
        preview->half_rgba.size() == std::size_t(preview->width) * preview->height) {
      auto texel_to_device = canvas.getTotalMatrix();
      texel_to_device.preScale(rect.width() / static_cast<float>(preview->width),
          rect.height() / static_cast<float>(preview->height));
      const auto density = texel_to_device.getMaxScale();
      // Use an adequate decoded preview before allocating any full-size GPU
      // storage. Perspective/unknown density stays on the full-source path.
      if (density > 0 && density <= 1) pixels = preview;
    }
  }
  const auto placeholder = [&] {
    ++metrics.image_surface_failures;
    SkPaint paint; paint.setColor4f({.16F,.16F,.18F,1}); canvas.drawRect(rect,paint);
    paint.setColor4f({.65F,.25F,.12F,1}); paint.setStrokeWidth(2);
    canvas.drawLine(rect.left(),rect.top(),rect.right(),rect.bottom(),paint);
    canvas.drawLine(rect.right(),rect.top(),rect.left(),rect.bottom(),paint);
  };
  auto image = item.video_retime
      ? retimed_image(canvas, item, canvas.getTotalMatrix().mapRect(rect).width(), metrics) : sk_sp<SkImage>{};
  if (!image) image = resident_image(canvas, pixels, metrics);
  // An interactive draw refuses a full source above the resident budget; show its preview.
  if (!image && progressive_draw_active() && pixels == item.image_pixels && pixels && pixels->preview)
    image = resident_image(canvas, pixels->preview, metrics);
  // A pending scan or video frame with nothing held yet draws nothing until it lands.
  if (!image) { if (!item.image_pending) placeholder(); return true; }
  SkPaint paint; paint.setAlphaf(item.stale ? .55F : 1.F);
  // Anti-aliasing Off output keeps placed pixels hard instead of filtering them.
  const auto sampling = artwork_antialias()
      ? SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear) : SkSamplingOptions(SkFilterMode::kNearest);
  if (item.scan_cleanup) paint.setColorFilter(scan_cleanup_filter(*item.scan_cleanup));
  if (item.raster_warp) {
    // A Rig Binding warp: the texture stays in the image's rest frame.
    const auto& warp = *item.raster_warp;
    const auto local = SkMatrix::RectToRect(SkRect::MakeIWH(image->width(), image->height()), sk_rect(warp.rest_domain));
    paint.setShader(image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, sampling, &local));
    const SkRect visible = canvas.getLocalClipBounds();
    for (const auto& patch : warp.patches)
      if (SkRect::Intersects(sk_rect(patch.target_bounds), visible)) draw_raster_warp_patch(canvas, patch, paint, metrics);
    return true;
  }
  canvas.drawImageRect(image, rect, sampling, &paint);
  ++metrics.draw_calls;
  return true;
}
sk_sp<SkImage> resident_image(SkCanvas& canvas, const std::shared_ptr<const core::ImagePixels>& pixels, SceneDrawMetrics& metrics) {
  if (!pixels || (pixels->half_rgba.empty() && !pixels->external)) return {};
  if(auto frame=std::dynamic_pointer_cast<const core::GltfFrame>(pixels->external)) {
#ifdef VECTO_GLTF_CANVAS
    return gltf::canvas_image(canvas,std::move(frame),progressive_draw_active());
#else
    // Unsupported previews retain sampled intent/status; never invoke an offline
    // renderer from the interactive bitmap fallback. Explicit output still fails.
    if(progressive_draw_active()) return {};
    (void)frame->cpu_pixels(); // Explicit output must report the missing adapter.
    return {};
#endif
  }
  auto& cache = image_cache();
  const ImageKey key{pixels.get(), canvas.recordingContext()};
  auto it = cache.entries.find(key);
  if (it != cache.entries.end() && it->second.source.lock() != pixels) {
    cache.erase(it);
    it = cache.entries.end();
  }
  const auto full_bytes = std::size_t(pixels->width) * pixels->height * sizeof(core::HalfPixel);
  const bool created = it == cache.entries.end();
  if (created) {
    auto* direct = GrAsDirectContext(canvas.recordingContext());
    // GPU textures carry mipmaps. Raster canvases read the pixels in place, but
    // their image keeps the pixels alive, so it still counts against the budget.
    const auto bytes = direct ? full_bytes * 4 / 3 : full_bytes;
    constexpr std::size_t budget = 512ULL * 1024 * 1024 * 4 / 3;  // 512 MiB of pixels plus mipmaps
    const bool retain = bytes <= budget;
    // Interactive draws show the preview for an image above the budget; only
    // complete draws (Final output) pay for an uncached full-quality upload.
    if (!retain && progressive_draw_active()) return {};
    // Background draws (playback cache warming, exports) draw each frame once: they evict other background
    // images first, so the image a live view shows stays resident instead of uploading again in the next
    // interactive frame (an edit during a fill).
    // Images this scene draw already used stay resident: evicting one for the next would
    // re-upload both on every frame (a comp of many 4K passes never finished uploading).
    // A draw's own working set may exceed the budget; later draws evict it back down.
    const bool live = progressive_draw_active();
    while (retain && cache.bytes + bytes > budget && !cache.recency.empty()) {
      auto victim = std::prev(cache.recency.end());
      if (cache.entries.at(*victim).working_set == cache.working_set) break;
      if (!live)
        for (auto older = cache.recency.rbegin(); older != cache.recency.rend(); ++older)
          if (const auto& candidate = cache.entries.at(*older); !candidate.live && candidate.working_set != cache.working_set) {
            victim = std::prev(older.base());
            break;
          }
      cache.erase(cache.entries.find(*victim));
    }
    ResidentImage entry{pixels, {}, {}, {}, 0, bytes, {}, live, cache.working_set};
    // Compact render passes upload in bands like decoded stills; other external pixels are video planes.
    const bool compact = core::compact_pixels(*pixels);
    // A Cryptomatte matte or ID-color image renders from its layer's resident ranks.
    if (const auto* crypto = core::cryptomatte_image(*pixels); crypto && direct) {
      entry.image = cryptomatte_texture(canvas, *crypto, metrics);
      if (!entry.image) return {};
    } else if (pixels->external && !compact) {
      entry.image = video_image(canvas, pixels->external);
    }
    if (!entry.image) {
      const auto cpu = pixels->external && !compact ? pixels->external->cpu_pixels() : pixels;
      if (!cpu || !core::has_cpu_pixels(*cpu)) return {};
      if (!direct) {
        entry.image = half_raster_image(core::rgba_pixels(cpu));
      } else if (cpu != pixels) {
        // Software video fallback: a one-shot upload of a disposable frame.
        entry.image = SkImages::TextureFromImage(direct, half_raster_image(cpu), skgpu::Mipmapped::kNo, skgpu::Budgeted::kNo);
      } else {
        entry.upload = mipmapped_target(direct, *cpu);
        if (!entry.upload) return {};
        if (retain && cpu->preview && progressive_draw_active() && full_bytes > kImageUploadBandBytes) {
          const auto& preview = *cpu->preview;
          auto target = mipmapped_target(direct, preview);
          const auto info = SkImageInfo::Make(int(preview.width), int(preview.height), kRGBA_F16_SkColorType, kPremul_SkAlphaType);
          if (target && target->getCanvas()->writePixels(info, preview.half_rgba.data(), info.minRowBytes(), 0, 0))
            entry.preview = target->makeImageSnapshot();
        }
      }
      if (!entry.upload) { ++metrics.image_uploads; metrics.image_upload_bytes += full_bytes; }
    }
    if (!entry.image && !entry.upload) return {};
    // The resident budget limits retention, not full-quality rendering. Oversized
    // images complete a one-shot upload and are released after the draw.
    if (!retain) {
      if (entry.upload) {
        while (entry.uploaded_rows < pixels->height) {
          if (!upload_band(entry, *pixels)) return {};
        }
        entry.image = entry.upload->makeImageSnapshot();
        ++metrics.image_uploads;
        metrics.image_upload_bytes += full_bytes;
      }
      return entry.image;
    }
    cache.recency.push_front(key);
    entry.position = cache.recency.begin();
    it = cache.entries.emplace(key, std::move(entry)).first;
    cache.bytes += bytes;
  } else if (!it->second.upload) {
    ++metrics.image_cache_hits;
  }
  cache.recency.splice(cache.recency.begin(), cache.recency, it->second.position);
  auto& entry = it->second;
  entry.live = entry.live || progressive_draw_active();
  entry.working_set = cache.working_set;
  if (!entry.upload) return entry.image;
  // Live frames draw the preview, then upload one band per frame from the next
  // one on; any other draw (exports, playback warming, frames without a
  // preview) completes the upload now.
  const bool progressive = entry.preview && progressive_draw_active();
  if (progressive && created) {
    ++metrics.provisional_effect_stages;
    metrics.paint_refine_pending = true;
    return entry.preview;
  }
  if (progressive) {
    // Tiles and nested scopes draw an image several times per frame: one band per image per
    // frame, and none past the frame's deadline once a band went up.
    const auto deadline = progressive_draw_deadline();
    if (entry.band_draw == cache.draw ||
        (cache.band_draw == cache.draw && deadline && std::chrono::steady_clock::now() >= *deadline)) {
      ++metrics.provisional_effect_stages;
      metrics.paint_refine_pending = true;
      return entry.preview;
    }
    entry.band_draw = cache.band_draw = cache.draw;
  }
  do {
    if (!upload_band(entry, *pixels)) { cache.erase(it); return {}; }
  } while (entry.uploaded_rows < pixels->height && !progressive);
  if (entry.uploaded_rows < pixels->height) {
    ++metrics.provisional_effect_stages;
    metrics.paint_refine_pending = true;
    return entry.preview;
  }
  entry.image = entry.upload->makeImageSnapshot();
  entry.upload.reset();
  entry.preview.reset();
  ++metrics.image_uploads; metrics.image_upload_bytes += full_bytes;
  return entry.image;
}
} // namespace vecto::renderer::detail
#include "skia_paint_layer_draw.inc"
