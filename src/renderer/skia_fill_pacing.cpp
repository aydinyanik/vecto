#include "skia_fill_pacing.hpp"

#include <algorithm>
#include <mutex>

namespace vecto::renderer {

struct FillGpuPacer::Ticket::State final {
  mutable std::mutex mutex;
  unsigned in_flight{};
  double queued_ms{};
  // The GPU work of the latest unit, the guess for the next one. A fill starts assuming half a
  // budget, so heavy frames never start as a burst before the first one is measured.
  double latest_ms{kQueuedFillGpuMs / 2.0};
  std::chrono::steady_clock::time_point last_completion{};
};

FillGpuPacer::FillGpuPacer() : state_(std::make_shared<Ticket::State>()) {}

bool FillGpuPacer::ready() const {
  const std::scoped_lock lock(state_->mutex);
  if (state_->in_flight == 0) return true;
  return state_->in_flight < kFillUnitsInFlight && state_->queued_ms + state_->latest_ms <= kQueuedFillGpuMs;
}

unsigned FillGpuPacer::in_flight() const {
  const std::scoped_lock lock(state_->mutex);
  return state_->in_flight;
}

FillGpuPacer::Ticket FillGpuPacer::begin() {
  Ticket ticket;
  ticket.state_ = state_;
  ticket.submitted_ = std::chrono::steady_clock::now();
  const std::scoped_lock lock(state_->mutex);
  ticket.milliseconds_ = state_->latest_ms;
  ++state_->in_flight;
  state_->queued_ms += ticket.milliseconds_;
  return ticket;
}

void FillGpuPacer::Ticket::complete() {
  if (!state_) return;
  const auto now = std::chrono::steady_clock::now();
  {
    const std::scoped_lock lock(state_->mutex);
    state_->in_flight -= std::min(state_->in_flight, 1U);
    state_->queued_ms = state_->in_flight ? std::max(0.0, state_->queued_ms - milliseconds_) : 0.0;
    // The queue is serial: a unit's GPU time is from when it could start (its submit, or the
    // previous completion) to its completion. Observed at the next poll, so it errs long.
    const auto start = std::max(submitted_, state_->last_completion);
    state_->latest_ms = std::chrono::duration<double, std::milli>(now - start).count();
    state_->last_completion = now;
  }
  state_.reset();
}

}  // namespace vecto::renderer
