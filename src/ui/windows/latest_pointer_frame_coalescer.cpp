#include "latest_pointer_frame_coalescer.hpp"

namespace vecto::ui::windows {

LatestPointerFrameCoalescer::LatestPointerFrameCoalescer(QObject* owner, std::function<void(QPointF)> apply,
                                     bool suppress_duplicate_positions)
  : apply_(std::move(apply)), suppress_duplicate_positions_(suppress_duplicate_positions) {
  timer_.setSingleShot(true);
  timer_.setTimerType(Qt::PreciseTimer);
  timer_.setInterval(0);
  QObject::connect(&timer_, &QTimer::timeout, owner, [this] { dispatch_pending(); });
}

void LatestPointerFrameCoalescer::begin_gesture() noexcept {
  discard();
  last_applied_.reset();
}

void LatestPointerFrameCoalescer::offer(QPointF absolute_pointer) {
  ++metrics_.samples_received;
  pending_ = absolute_pointer;
  if (!timer_.isActive()) timer_.start();
}

void LatestPointerFrameCoalescer::flush(QPointF final_absolute_pointer) {
  ++metrics_.samples_received;
  pending_ = final_absolute_pointer;
  timer_.stop();
  dispatch_pending();
}

void LatestPointerFrameCoalescer::discard() noexcept {
  timer_.stop();
  pending_.reset();
  last_applied_.reset();
}

PointerFrameMetrics LatestPointerFrameCoalescer::metrics() const noexcept { return metrics_; }

void LatestPointerFrameCoalescer::dispatch_pending() {
  if (!pending_) return;
  const QPointF pointer = *pending_;
  pending_.reset();
  if (suppress_duplicate_positions_ && last_applied_ && *last_applied_ == pointer) return;
  last_applied_ = pointer;
  ++metrics_.updates_applied;
  apply_(pointer);
}

}  // namespace vecto::ui::windows
