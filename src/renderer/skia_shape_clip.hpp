#pragma once
#include "skia_scene_draw_internal.hpp"
#include "skia_adapter_conversions.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkShader.h"
#include <deque>
#include <algorithm>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
// Most shapes use the existing bounded canonical-path cache and a native path
// clip. Multipart shapes use an alpha union, preserving each member's fill rule
// without Boolean geometry or a CPU/GPU readback.
inline void apply_shape_clip(SkCanvas& canvas,
    const std::shared_ptr<const core::EvaluatedShapeClip>& shape,
    core::AffineTransform to_canvas, SceneDrawMetrics& metrics) {
  if (!shape) return;
  const auto matrix = canvas.getLocalToDevice();
  canvas.concat(sk_matrix(to_canvas));
  if (shape->paths.size() == 1 && shape->paths.front().path) {
    const auto& part = shape->paths.front();
    canvas.concat(sk_matrix(part.to_clip));
    canvas.clipPath(cached_sk_path(part.path, metrics), artwork_antialias());
  } else if (shape->paths.empty() || shape->bounds.width <= 0 || shape->bounds.height <= 0) {
    canvas.clipRect(SkRect::MakeEmpty());
  } else {
    struct Entry {
      std::weak_ptr<const core::EvaluatedShapeClip> owner;
      sk_sp<SkShader> shader;
    };
    auto& cache = render_caches().get<std::deque<Entry>>();
    std::erase_if(cache, [](const auto& entry) { return entry.owner.expired(); });
    auto found = std::ranges::find_if(cache, [&](const auto& entry) { return entry.owner.lock() == shape; });
    if (found == cache.end()) {
      const auto b = shape->bounds;
      const auto bounds = SkRect::MakeXYWH(b.x, b.y, b.width, b.height);
      SkPictureRecorder recorder;
      auto* mask = recorder.beginRecording(bounds);
      SkPaint paint; paint.setColor(SK_ColorWHITE); paint.setAntiAlias(artwork_antialias());
      for (const auto& part : shape->paths) if (part.path) {
        mask->save(); mask->concat(sk_matrix(part.to_clip));
        mask->drawPath(cached_sk_path(part.path, metrics), paint); mask->restore();
      }
      // Picture tiles start at (0,0); restore the recorded bounds' origin.
      const auto origin = SkMatrix::Translate(bounds.x(), bounds.y());
      auto shader = recorder.finishRecordingAsPicture()->makeShader(
          SkTileMode::kDecal, SkTileMode::kDecal, SkFilterMode::kLinear, &origin, nullptr);
      if (cache.size() == 32) cache.pop_front();
      cache.push_back({shape, std::move(shader)});
      found = std::prev(cache.end());
    }
    canvas.clipShader(found->shader);
  }
  canvas.setMatrix(matrix);
  ++metrics.clip_groups;
}
} // namespace vecto::renderer::detail
