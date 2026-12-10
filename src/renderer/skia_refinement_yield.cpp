#include "skia_refinement_yield.hpp"

#include "vecto/core/interaction_trace.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>

namespace vecto::renderer {
namespace {

thread_local RefinementYieldScope* active_scope{};
std::atomic<RefinementInputProbe> input_probe{};

}  // namespace

RefinementYieldScope::RefinementYieldScope(GrDirectContext* context) noexcept
    : context_(input_probe.load() ? context : nullptr), previous_(active_scope) {
  active_scope = this;
}

RefinementYieldScope::~RefinementYieldScope() { active_scope = previous_; }

void set_refinement_input_probe(RefinementInputProbe probe) noexcept { input_probe.store(probe); }

bool refinement_abandoned() noexcept { return active_scope && active_scope->abandoned_; }

bool refinement_yield(const char* piece) noexcept {
  auto* scope = active_scope;
  if (!scope || !scope->context_) return true;
  if (scope->abandoned_) return false;
  const auto probe = input_probe.load();
  const auto abandon = [&](double waited) {
    scope->abandoned_ = true;
    core::interaction_trace("YIELD", "piece=%s index=%d abandoned=1 wait_ms=%.1f", piece, scope->pieces_, waited);
    return false;
  };
  if (probe()) return abandon(0.0);
  // Submit this piece, then wait for the previous one: the GPU always has the next piece queued
  // (no idle gap between pieces) and never more than two, so input waits for at most those two.
  // The finished flag outlives an abandoned wait: Skia calls the proc whenever the GPU is done.
  auto finished = std::make_shared<std::atomic<bool>>(false);
  GrFlushInfo flush;
  flush.fFinishedContext = new std::shared_ptr<std::atomic<bool>>(finished);
  flush.fFinishedProc = [](void* context) {
    auto* flag = static_cast<std::shared_ptr<std::atomic<bool>>*>(context);
    (*flag)->store(true);
    delete flag;
  };
  scope->context_->flush(flush);
  scope->context_->submit(GrSyncCpu::kNo);
  ++scope->pieces_;
  const auto previous = std::exchange(scope->in_flight_, std::move(finished));
  const double begin = core::interaction_trace_now();
  // A short spin: Windows sleeps in steps of 1-16 ms, a large share of a 2 ms piece.
  while (previous && !previous->load()) {
    if (probe()) return abandon(core::interaction_trace_now() - begin);
    std::this_thread::yield();
    scope->context_->checkAsyncWorkCompletion();
  }
  core::interaction_trace("YIELD", "piece=%s index=%d abandoned=0 wait_ms=%.1f", piece, scope->pieces_,
      core::interaction_trace_now() - begin);
  return true;
}

void draw_paint_in_bands(SkCanvas& canvas, const SkPaint& paint, int width, int height, const char* piece) {
  auto* scope = active_scope;
  if (!scope || !scope->yielding() || width <= 0 || height <= 0) {
    canvas.drawPaint(paint);
    return;
  }
  const int rows = static_cast<int>(std::max<long long>(64, kRefinementBandPixels / width));
  for (int top = 0; top < height; top += rows) {
    if (!refinement_yield(piece)) return;
    canvas.save();
    canvas.clipRect(SkRect::MakeLTRB(0.F, static_cast<float>(top), static_cast<float>(width),
                                     static_cast<float>(std::min(height, top + rows))));
    canvas.drawPaint(paint);
    canvas.restore();
  }
}

}  // namespace vecto::renderer
