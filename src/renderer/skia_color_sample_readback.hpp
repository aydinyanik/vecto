#pragma once

// Platform-neutral presenter working-color sampling: gathers requested preview
// pixels into one bounded atlas row and starts Skia's asynchronous readback.
// ColorSampler owns validation, batch lists, the eyedropper snapshot and metrics;
// presenters supply the live image, their health and any platform fence signal.

#include "vecto/application/color_sampling.hpp"
#include "vecto/application/composition_proof.hpp"
#include "vecto/core/color.hpp"
#include "composition_presenter_types.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::renderer::detail {

struct ColorSampleBatch {
  application::ColorSampleRequest result;
  sk_sp<SkSurface> atlas;
  std::chrono::steady_clock::time_point started;
  std::uint64_t epoch{};
  bool gpu_finished{};
};

// Marks the batch pending and starts the readback. Returns false, leaving the
// request failed, when the atlas cannot be allocated.
inline bool start_color_sample_readback(GrDirectContext* context, const sk_sp<SkImage>& source,
    const std::vector<application::ColorSamplePoint>& points,
    const std::shared_ptr<ColorSampleBatch>& batch) {
  using SampleResult = application::ColorSampleResult;
  // Gather only the requested pixels. This row is bounded to 8 KiB of F16 data;
  // neither a full-frame readback nor one GPU transfer per gradient stop is needed.
  const int count = static_cast<int>(points.size());
  batch->atlas = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes,
      SkImageInfo::Make(count,1,kRGBA_F16_SkColorType,kPremul_SkAlphaType));
  if (!batch->atlas) return false;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
  for (int i = 0; i < count; ++i) {
    const auto p = points[i];
    batch->atlas->getCanvas()->drawImageRect(source,
        SkRect::MakeXYWH(float(p.x),float(p.y),1,1), SkRect::MakeXYWH(float(i),0,1,1),
        SkSamplingOptions(SkFilterMode::kNearest), &paint, SkCanvas::kStrict_SrcRectConstraint);
  }
  batch->result->state = SampleResult::State::pending;
  // Callback state has no presenter/widget pointers and survives cancellation/shutdown.
  auto* owner_state = new std::shared_ptr<ColorSampleBatch>(batch);
  batch->atlas->asyncRescaleAndReadPixels(
      SkImageInfo::Make(count,1,kRGBA_F32_SkColorType,kUnpremul_SkAlphaType),
      SkIRect::MakeWH(count,1), SkImage::RescaleGamma::kSrc, SkImage::RescaleMode::kNearest,
      [](void* raw, std::unique_ptr<const SkImage::AsyncReadResult> pixels) {
        std::unique_ptr<std::shared_ptr<ColorSampleBatch>> owner(
            static_cast<std::shared_ptr<ColorSampleBatch>*>(raw));
        auto& batch = **owner; batch.gpu_finished = true;
        if (batch.result->state != SampleResult::State::pending) return;
        if (!pixels || pixels->count() != 1) { batch.result->state = SampleResult::State::failed; return; }
        const auto* rgba = static_cast<const float*>(pixels->data(0));
        for (int i = 0; i < batch.atlas->width(); ++i) {
          const auto* p = rgba + i*4;
          const core::Color color = p[3] > 0
              ? core::Color{p[0],p[1],p[2],p[3],core::ColorSpace::linear_srgb}
              : core::Color{0.,0.,0.,0.,core::ColorSpace::linear_srgb};
          if (!core::valid_color(color)) { batch.result->state = SampleResult::State::failed; return; }
          batch.result->colors.push_back(color);
        }
        batch.result->state = SampleResult::State::ready;
      }, owner_state);
  return true;
}

class ColorSampler final {
 public:
  using SampleResult = application::ColorSampleResult;

  // Rendering may change the live view; an eyedropper keeps its original image.
  void invalidate(bool preserve_snapshot = false) {
    if (preserve_snapshot && snapshot_) return;
    snapshot_.reset();
    ++epoch_;
    for (auto& batch : batches_)
      if (batch->result->state != SampleResult::State::canceled)
        batch->result->state = SampleResult::State::failed;
  }
  bool begin_snapshot(const sk_sp<SkImage>& live) {
    if (!live || snapshot_) return false;
    snapshot_ = live; // Immutable GPU image; no readback or eager copy.
    return true;
  }
  void end_snapshot() {
    if (snapshot_) invalidate();
  }
  // `available` is the presenter's health. Points must lie inside the sampled
  // image and, when non-empty, the visible extent. `signal` runs after the GPU
  // submission for platforms that fence it; false fails the request.
  template <class Signal>
  application::ColorSampleRequest request(GrDirectContext* context, const sk_sp<SkImage>& live,
      bool available, application::PhysicalSize visible,
      const std::vector<application::ColorSamplePoint>& points, PresenterMetrics& metrics,
      Signal&& signal) {
    auto result = std::make_shared<SampleResult>();
    result->state = SampleResult::State::failed;
    const auto start = std::chrono::steady_clock::now();
    poll(context, available, metrics);
    const auto& source = snapshot_ ? snapshot_ : live;
    if (!available || !source || points.empty() ||
        points.size() > application::maximum_color_samples || batches_.size() >= 4)
      return result;
    for (const auto& point : points)
      if (point.x < 0 || point.y < 0 || point.x >= source->width() || point.y >= source->height() ||
          (!visible.empty() && (static_cast<std::uint32_t>(point.x) >= visible.width ||
                                static_cast<std::uint32_t>(point.y) >= visible.height)))
        return result;
    auto batch = std::make_shared<ColorSampleBatch>();
    batch->result = result; batch->epoch = epoch_; batch->started = start;
    // Both pinned backends support asynchronous transfer-buffer readback.
    if (!start_color_sample_readback(context, source, points, batch)) return result;
    batches_.push_back(batch);
    metrics.peak_sample_batches = std::max(metrics.peak_sample_batches,
        static_cast<std::uint32_t>(batches_.size()));
    ++metrics.explicit_sample_readbacks;
    metrics.explicit_sample_pixels += points.size();
    if (!context->submit(GrSyncCpu::kNo)) result->state = SampleResult::State::failed;
    ++metrics.gpu_submissions;
    if (!signal()) result->state = SampleResult::State::failed;
    metrics.maximum_sample_submit_ms = std::max(metrics.maximum_sample_submit_ms,
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
    return result;
  }
  void poll(GrDirectContext* context, bool available, PresenterMetrics& metrics) {
    if (!context || batches_.empty()) return;
    const auto start = std::chrono::steady_clock::now();
    context->checkAsyncWorkCompletion();
    for (const auto& batch : batches_) {
      if (!batch->gpu_finished) continue;
      if (batch->result->state == SampleResult::State::ready)
        batch->result->state = available && batch->epoch == epoch_
            ? SampleResult::State::complete : SampleResult::State::failed;
      metrics.maximum_sample_readback_ms = std::max(metrics.maximum_sample_readback_ms,
          std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-batch->started).count());
    }
    std::erase_if(batches_, [](const auto& batch) { return batch->gpu_finished; });
    metrics.maximum_sample_poll_ms = std::max(metrics.maximum_sample_poll_ms,
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
  }
  [[nodiscard]] std::uint64_t revision() const noexcept { return epoch_; }
  // Before the GPU context goes away; pending callbacks keep their own batch reference.
  void clear() {
    invalidate();
    batches_.clear();
  }
  // Terminal quarantine: detach readback atlases instead of releasing GPU state.
  void abandon() {
    invalidate();
    for (auto& batch : batches_) (void)batch->atlas.release();
    batches_.clear();
  }

 private:
  std::vector<std::shared_ptr<ColorSampleBatch>> batches_;
  std::uint64_t epoch_{};
  sk_sp<SkImage> snapshot_;
};

}  // namespace vecto::renderer::detail
