#include "skia_motion_exposure.hpp"

#include "skia_playback_cache.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_scratch_surface.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkString.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

namespace vecto::renderer::detail {
namespace {

constexpr std::size_t kMaximumTaps = 128;
// Two float4 rows per tap: the affine from a stage pixel to an image pixel, and the weight.
using TapRows = std::array<float, kMaximumTaps * 8>;

// Unclamped sum of exposures: kPlus would clamp HDR and negative working-space values.
sk_sp<SkBlender> additive_exposure_blender() {
  static const auto sum = SkRuntimeEffect::MakeForBlender(SkString(R"(
    half4 main(half4 source, half4 destination) {
      return source + destination;
    }
  )"));
  if (!sum.effect) throw std::runtime_error(std::string("Exposure sum shader: ") + sum.errorText.c_str());
  return SkRuntimeBlendBuilder(sum.effect).makeBlender();
}

// Writes the tap's rows. A tap without weight, or with a collapsed transform, keeps a zero
// weight and adds no coverage.
void fill_tap_rows(float* row, const core::EvaluatedEchoSample& tap, core::Rect bounds,
                   core::Point image_origin, double raster_scale) {
  if (tap.opacity <= 0) return;
  const auto inverse = core::inverse(tap.to_owner);
  if (!inverse) return;
  const auto& m = *inverse;
  row[0] = static_cast<float>(m.a);
  row[1] = static_cast<float>(m.c);
  row[2] = static_cast<float>(raster_scale * (m.a * bounds.x + m.c * bounds.y + m.tx - image_origin.x));
  row[4] = static_cast<float>(m.b);
  row[5] = static_cast<float>(m.d);
  row[6] = static_cast<float>(raster_scale * (m.b * bounds.x + m.d * bounds.y + m.ty - image_origin.y));
  row[7] = static_cast<float>(tap.opacity);
}

}  // namespace

void draw_motion_exposure(SkCanvas& target, const core::EvaluatedEchoSample* samples,
                          std::size_t sample_count, const sk_sp<SkImage>& image,
                          core::Point image_origin, SkISize stage, core::Rect bounds,
                          double raster_scale, float weight, sk_sp<SkBlender> blender,
                          SceneDrawMetrics& metrics) {
  static const auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader image;
    uniform float4 rows[256];
    uniform int sampleCount;
    uniform float weight;
    half4 main(float2 p) {
      float4 total = float4(0);
      for (int i = 0; i < 128; ++i) {
        if (i >= sampleCount) break;
        float4 x = rows[2*i], y = rows[2*i+1];
        if (y.w != 0) total += y.w * float4(image.eval(float2(dot(x.xy,p)+x.z, dot(y.xy,p)+y.z)));
      }
      return half4(total * weight);
    }
  )"));
  const auto& exposure = compiled.effect;
  if (!exposure) throw std::runtime_error(std::string("Motion Blur exposure shader: ") + compiled.errorText.c_str());
  if (sample_count == 0) return;
  if (sample_count > kMaximumTaps) throw std::runtime_error("Motion Blur sample budget exceeded");
  TapRows rows{};
  for (std::size_t i = 0; i < sample_count; ++i)
    fill_tap_rows(rows.data() + i * 8, samples[i], bounds, image_origin, raster_scale);
  SkRuntimeShaderBuilder builder(exposure);
  builder.child("image") = image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                            SkSamplingOptions{SkFilterMode::kLinear});
  builder.uniform("rows").set(rows.data(), static_cast<int>(rows.size()));
  builder.uniform("sampleCount") = static_cast<int>(sample_count);
  builder.uniform("weight") = weight;
  SkPaint paint;
  paint.setShader(builder.makeShader());
  if (blender) paint.setBlender(std::move(blender));
  else paint.setBlendMode(SkBlendMode::kSrc);
  target.drawRect(SkRect::MakeWH(static_cast<float>(stage.width()), static_cast<float>(stage.height())), paint);
  ++metrics.draw_calls;
}

struct MotionBlurSnapshotStage::State final {
  const core::EvaluatedEffect& effect;
  sk_sp<SkImage> original;
  core::Rect bounds;
  double raster_scale;
  core::EvaluationQuality quality;
  SceneDrawMetrics& metrics;
  // One raster rectangle serves every snapshot of the stage: its position in the stage's
  // space and its size in pixels. Without one, every tap replays the stage input.
  bool pictures{};
  core::Point picture_origin{};
  int picture_width{};
  int picture_height{};
  // Shared snapshots, each drawn once. Snapshot `index` of the effect lies in cell
  // `index` of this grid; a cell is the picture plus a clear pixel on every side.
  sk_sp<SkImage> atlas;
  int atlas_columns{};
  // Otherwise an exposure draws each picture it needs into this surface, one at a time.
  sk_sp<SkSurface> scratch;

  void draw_picture(SkCanvas& target, const core::DrawItem& item, float left, float top) const {
    SkAutoCanvasRestore restore(&target, true);
    target.clipRect(SkRect::MakeXYWH(left, top, static_cast<float>(picture_width),
                                     static_cast<float>(picture_height)));
    target.translate(left, top);
    target.scale(static_cast<float>(raster_scale), static_cast<float>(raster_scale));
    target.translate(static_cast<float>(-picture_origin.x), static_cast<float>(-picture_origin.y));
    // A source of another time is not part of this frame: never retain it in the playback cache.
    const PlaybackRenderSuspend other_time;
    (void)draw_live_effect_item(target, item, quality, metrics, true);
  }

  // The atlas position of the first picture pixel of a snapshot.
  [[nodiscard]] std::optional<SkPoint> atlas_cell(const core::DrawItem* item) const {
    const auto& snapshots = effect.motion_blur_snapshots;
    for (std::size_t index = 0; index < snapshots.size(); ++index) {
      if (snapshots[index].item.get() != item) continue;
      const int column = static_cast<int>(index) % atlas_columns;
      const int row = static_cast<int>(index) / atlas_columns;
      return SkPoint::Make(static_cast<float>(column * (picture_width + 2) + 1),
                           static_cast<float>(row * (picture_height + 2) + 1));
    }
    return std::nullopt;
  }

  void expose_from_atlas(SkCanvas& target, const std::vector<core::EvaluatedEchoSample>& taps) const;
  void expose_in_turn(SkCanvas& target, const std::vector<core::EvaluatedEchoSample>& taps) const;
};

MotionBlurSnapshotStage::MotionBlurSnapshotStage(SkCanvas& stage, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& original, core::Rect bounds, double raster_scale,
    core::EvaluationQuality quality, bool shared, SceneDrawMetrics& metrics)
    : state_(new State{effect, original, bounds, raster_scale, quality, metrics}) {
  auto& state = *state_;
  // The rectangle starts on a stage pixel, so an unmoved, unchanged picture is resampled
  // exactly. Its size is rounded up to keep the surfaces across frames while the shape
  // changes a little.
  constexpr int kSizeStep = 64;
  constexpr int kMaximumDimension = 16384;
  constexpr std::size_t kMaximumAtlasBytes = std::size_t{256} * 1024 * 1024;
  std::optional<core::Rect> covered;
  for (const auto& snapshot : effect.motion_blur_snapshots)
    covered = covered ? core::united(*covered, snapshot.picture_bounds) : snapshot.picture_bounds;
  if (!covered) return;
  const auto round_up = [&](double extent) {
    const int pixels = std::max(1, static_cast<int>(std::ceil(extent * raster_scale)));
    return (pixels + kSizeStep - 1) / kSizeStep * kSizeStep;
  };
  state.picture_origin.x = bounds.x + std::floor((covered->x - bounds.x) * raster_scale) / raster_scale;
  state.picture_origin.y = bounds.y + std::floor((covered->y - bounds.y) * raster_scale) / raster_scale;
  state.picture_width = round_up(covered->x + covered->width - state.picture_origin.x);
  state.picture_height = round_up(covered->y + covered->height - state.picture_origin.y);
  if (state.picture_width > kMaximumDimension || state.picture_height > kMaximumDimension) {
    ++metrics.effect_surface_failures;
    return;
  }
  const auto info = original->imageInfo();
  if (shared) {
    const int count = static_cast<int>(effect.motion_blur_snapshots.size());
    const int columns = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
    const int rows = (count + columns - 1) / columns;
    const int width = columns * (state.picture_width + 2);
    const int height = rows * (state.picture_height + 2);
    const auto atlas_info = info.makeWH(width, height);
    // Too large an atlas falls back to drawing the pictures one at a time, per exposure.
    if (width <= kMaximumDimension && height <= kMaximumDimension &&
        atlas_info.computeMinByteSize() <= kMaximumAtlasBytes) {
      if (auto surface = stage.makeSurface(atlas_info)) {
        ++metrics.effect_surface_allocations;
        state.pictures = true;
        state.atlas_columns = columns;
        auto* canvas = surface->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        for (int index = 0; index < count; ++index)
          state.draw_picture(*canvas, *effect.motion_blur_snapshots[static_cast<std::size_t>(index)].item,
              static_cast<float>(index % columns * (state.picture_width + 2) + 1),
              static_cast<float>(index / columns * (state.picture_height + 2) + 1));
        state.atlas = surface->makeImageSnapshot();
        return;
      }
    }
  }
  state.scratch = scratch_surface(stage, info.makeWH(state.picture_width, state.picture_height),
                                  ScratchSurfaceSite::motion_blur_snapshot);
  if (state.scratch) {
    ++metrics.effect_surface_allocations;
    state.pictures = true;
  } else {
    ++metrics.effect_surface_failures;
  }
}

MotionBlurSnapshotStage::~MotionBlurSnapshotStage() = default;

void MotionBlurSnapshotStage::expose(SkCanvas& target, const std::vector<core::EvaluatedEchoSample>& taps) {
  if (state_->atlas && taps.size() <= kMaximumTaps) state_->expose_from_atlas(target, taps);
  else state_->expose_in_turn(target, taps);
}

void MotionBlurSnapshotStage::State::expose_from_atlas(
    SkCanvas& target, const std::vector<core::EvaluatedEchoSample>& taps) const {
  static const auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader atlas;
    uniform shader current;
    uniform float4 rows[256];
    // xy: the picture's first pixel in the atlas. z < 0: the tap replays the stage input.
    uniform float4 cells[128];
    uniform float2 pictureSize;
    uniform int sampleCount;
    half4 main(float2 p) {
      float4 total = float4(0);
      for (int i = 0; i < 128; ++i) {
        if (i >= sampleCount) break;
        float4 x = rows[2*i], y = rows[2*i+1];
        if (y.w != 0) {
          float2 q = float2(dot(x.xy,p)+x.z, dot(y.xy,p)+y.z);
          float4 cell = cells[i];
          if (cell.z < 0) {
            total += y.w * float4(current.eval(q));
          } else if (q.x > -0.5 && q.y > -0.5 && q.x < pictureSize.x + 0.5 && q.y < pictureSize.y + 0.5) {
            // The clear pixel around every cell keeps the picture's edge filtered.
            total += y.w * float4(atlas.eval(cell.xy + q));
          }
        }
      }
      return half4(total);
    }
  )"));
  if (!compiled.effect) throw std::runtime_error(std::string("Motion Blur atlas shader: ") + compiled.errorText.c_str());
  TapRows rows{};
  std::array<float, kMaximumTaps * 4> cells{};
  for (std::size_t i = 0; i < taps.size(); ++i) {
    const auto cell = taps[i].item ? atlas_cell(taps[i].item.get()) : std::nullopt;
    fill_tap_rows(rows.data() + i * 8, taps[i], bounds,
                  cell ? picture_origin : core::Point{bounds.x, bounds.y}, raster_scale);
    cells[i * 4] = cell ? cell->x() : 0;
    cells[i * 4 + 1] = cell ? cell->y() : 0;
    cells[i * 4 + 2] = cell ? 0.0F : -1.0F;
  }
  SkRuntimeShaderBuilder builder(compiled.effect);
  const SkSamplingOptions linear{SkFilterMode::kLinear};
  builder.child("atlas") = atlas->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, linear);
  builder.child("current") = original->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, linear);
  builder.uniform("rows").set(rows.data(), static_cast<int>(rows.size()));
  builder.uniform("cells").set(cells.data(), static_cast<int>(cells.size()));
  builder.uniform("pictureSize") = SkPoint::Make(static_cast<float>(picture_width),
                                                 static_cast<float>(picture_height));
  builder.uniform("sampleCount") = static_cast<int>(taps.size());
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  target.drawRect(SkRect::MakeWH(static_cast<float>(original->width()),
                                 static_cast<float>(original->height())), paint);
  ++metrics.draw_calls;
}

void MotionBlurSnapshotStage::State::expose_in_turn(
    SkCanvas& target, const std::vector<core::EvaluatedEchoSample>& taps) const {
  target.clear(SK_ColorTRANSPARENT);
  const auto stage = original->dimensions();
  // Taps of one snapshot follow each other: every run is one picture and one pass.
  for (std::size_t first = 0; first < taps.size();) {
    std::size_t end = first + 1;
    while (end < taps.size() && end - first < kMaximumTaps && taps[end].item == taps[first].item) ++end;
    const auto* item = taps[first].item.get();
    if (!item || !scratch) {
      // The stage input: the current picture, or no surface for the pictures.
      draw_motion_exposure(target, taps.data() + first, end - first, original, {bounds.x, bounds.y},
                           stage, bounds, raster_scale, 1.0F, additive_exposure_blender(), metrics);
    } else {
      auto* canvas = scratch->getCanvas();
      canvas->restoreToCount(1);
      canvas->resetMatrix();
      canvas->clear(SK_ColorTRANSPARENT);
      draw_picture(*canvas, *item, 0, 0);
      // The picture is released before the scratch surface is drawn into again.
      draw_motion_exposure(target, taps.data() + first, end - first, scratch->makeImageSnapshot(),
                           picture_origin, stage, bounds, raster_scale, 1.0F,
                           additive_exposure_blender(), metrics);
    }
    first = end;
  }
}

}  // namespace vecto::renderer::detail
