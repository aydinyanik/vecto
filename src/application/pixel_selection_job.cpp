#include "pixel_selection_job.hpp"
#include <utility>

namespace vecto::application {
PixelSelectionJob::~PixelSelectionJob() {
  worker_.request_stop();
  cancel();
  wake_.notify_all();
}
void PixelSelectionJob::cancel() {
  std::lock_guard lock(mutex_);
  ++generation_;
  cancellation_.request_stop();
  pending_ = {};
  ready_.reset();
  busy_ = false;
}
void PixelSelectionJob::request(Work work) {
  {
    std::lock_guard lock(mutex_);
    ++generation_;
    cancellation_.request_stop();
    pending_ = std::move(work);
    ready_.reset();
    busy_ = true;
  }
  if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
  wake_.notify_one();
}
bool PixelSelectionJob::busy() const {
  std::lock_guard lock(mutex_);
  return busy_;
}
std::optional<PixelSelectionResult> PixelSelectionJob::poll() {
  std::lock_guard lock(mutex_);
  if (!ready_) return std::nullopt;
  PixelSelectionResult result = std::move(*ready_);
  ready_.reset();
  busy_ = false;
  return result;
}
void PixelSelectionJob::run(std::stop_token stop) {
  while (!stop.stop_requested()) {
    std::unique_lock lock(mutex_);
    wake_.wait(lock, [&] { return stop.stop_requested() || static_cast<bool>(pending_); });
    if (stop.stop_requested()) return;
    auto work = std::exchange(pending_, {});
    const auto generation = generation_;
    cancellation_ = std::stop_source{};
    const auto token = cancellation_.get_token();
    lock.unlock();
    PixelSelectionResult result;
    try { result = work(token); }
    catch (const std::exception& error) { result.error = error.what(); }
    lock.lock();
    if (generation != generation_ || token.stop_requested()) continue;
    ready_ = std::move(result);
  }
}
} // namespace vecto::application
