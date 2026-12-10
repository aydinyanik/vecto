#include "vecto/core/paint_stroke_worker.hpp"

#include <chrono>
#include <cmath>
#include <utility>

namespace vecto::core {

PaintStrokeWorker::PaintStrokeWorker(PaintTileMap base, PaintPixelFormat format, PaintStrokeSettings settings,
                                     std::function<void()> published)
    : stroke_(std::move(base), format, settings), published_callback_(std::move(published)),
      keeps_ops_(settings.mode == PaintStrokeMode::heal) {
  stroke_.set_cancel_flag(&cancel_);
  thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

PaintStrokeWorker::~PaintStrokeWorker() {
  cancel_.store(true, std::memory_order_relaxed);
  thread_.request_stop();
  wake_.notify_all();
}

void PaintStrokeWorker::submit(std::vector<PaintStrokeOp> ops) {
  if (ops.empty()) return;
  if (keeps_ops_) submitted_.insert(submitted_.end(), ops.begin(), ops.end());
  {
    std::lock_guard lock(mutex_);
    any_submitted_ = true;
    queue_.insert(queue_.end(), std::make_move_iterator(ops.begin()), std::make_move_iterator(ops.end()));
  }
  wake_.notify_one();
}

std::optional<PaintTileMap> PaintStrokeWorker::take_published() {
  std::lock_guard lock(mutex_);
  return std::exchange(latest_, std::nullopt);
}

PaintTileMap PaintStrokeWorker::finish() {
  const auto trace_start = std::chrono::steady_clock::now();
  std::unique_lock lock(mutex_);
  const auto trace_queued = queue_.size();
  finishing_ = true;
  wake_.notify_one();
  idle_.wait(lock, [this] { return queue_.empty() && !busy_; });
  thread_.request_stop();
  wake_.notify_all();
  lock.unlock();
  thread_.join();
  const double trace_drain = paint_trace_since(trace_start);
  auto& finished = stroke_.finish();
  VECTO_PAINT_TRACE("pen-up: %zu ops still queued, drain %.1f ms, final publish %.1f ms", trace_queued, trace_drain,
                    paint_trace_since(trace_start) - trace_drain);
  return finished;
}

void PaintStrokeWorker::wait_for_publication() {
  std::unique_lock lock(mutex_);
  if (any_submitted_) idle_.wait(lock, [this] { return any_published_; });
}

void PaintStrokeWorker::finish_in_background(std::function<void()> done) {
  {
    std::lock_guard lock(mutex_);
    done_ = std::move(done);
    finishing_ = true;
  }
  wake_.notify_one();
}

PaintTileMap PaintStrokeWorker::take_finished() {
  if (thread_.joinable()) thread_.join();
  return std::move(finished_);
}

void PaintStrokeWorker::run(std::stop_token stop) {
  std::unique_lock lock(mutex_);
  for (;;) {
    const auto pending = [this] { return !queue_.empty() || finishing_; };
    // A publication the canvas could not take yet (both GPU display copies in
    // use) retries shortly, even without new dabs.
    bool retry = false;
    if (stroke_.publication_deferred()) retry = !wake_.wait_for(lock, stop, std::chrono::milliseconds(2), pending);
    else wake_.wait(lock, stop, pending);
    // Cancellation discards queued dabs; finish() drains them before stopping.
    if (stop.stop_requested()) return;
    if (queue_.empty() && !retry) {
      idle_.notify_all();
      if (finishing_) {
        auto done = std::exchange(done_, {});
        if (done) {
          lock.unlock();
          finished_ = stroke_.finish();
          done();
        }
        return;
      }
      continue;
    }
    auto ops = std::exchange(queue_, {});
    busy_ = true;
    lock.unlock();
    const auto trace_start = std::chrono::steady_clock::now();
    std::size_t trace_dabs = 0;
    double trace_radius = 0;
    // Every queued op is applied before publishing, so a slow frame never
    // drops stroke content; it only coalesces publications. A live end taper is
    // redrawn after each rewind, so provisional work before the batch's last
    // rewind is superseded and skipped (settled dabs are always kept).
    std::size_t last_rewind = 0;
    for (std::size_t i = 0; i < ops.size(); ++i)
      if (ops[i].kind == PaintStrokeOp::Kind::rewind_tail) last_rewind = i;
    for (std::size_t i = 0; i < ops.size(); ++i) {
      // Cancellation discards the rest of the batch too (finish() stops only once idle).
      if (stop.stop_requested()) return;
      const auto kind = ops[i].kind;
      if (i < last_rewind && (kind == PaintStrokeOp::Kind::provisional || kind == PaintStrokeOp::Kind::rewind_tail)) continue;
      stroke_.apply(ops[i]);
      ++trace_dabs;
      const auto& axes = ops[i].dab.axes;
      trace_radius += std::sqrt(std::abs(axes[0] * axes[3] - axes[1] * axes[2]));
    }
    const double trace_apply = paint_trace_since(trace_start);
    if (stop.stop_requested()) return;
    auto tiles = stroke_.publish();
    const double trace_publish = paint_trace_since(trace_start) - trace_apply;
    lock.lock();
    VECTO_PAINT_TRACE("worker batch: %zu ops, apply %.1f ms (%.2f ms/op), publish %.1f ms, %zu ops queued meanwhile, mean radius %.0f px",
                      trace_dabs, trace_apply, trace_dabs ? trace_apply / double(trace_dabs) : 0., trace_publish, queue_.size(),
                      trace_dabs ? trace_radius / double(trace_dabs) : 0.);
    latest_ = std::move(tiles);
    any_published_ = true;
    idle_.notify_all();
    busy_ = false;
    if (queue_.empty()) idle_.notify_all();
    lock.unlock();
    if (published_callback_) published_callback_();
    lock.lock();
  }
}

}  // namespace vecto::core
