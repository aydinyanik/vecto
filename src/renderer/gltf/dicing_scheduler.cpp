#include "dicing_scheduler.hpp"

#include <exception>
#include <utility>

namespace vecto::renderer::gltf {

DicedBatch dice_batch(const DicingBatch& batch) {
  DicedBatch result;
  result.key = batch.key;
  result.meshes.reserve(batch.meshes.size());
  for (const auto& mesh : batch.meshes) {
    result.meshes.push_back(dice_primitive(mesh, batch.camera));
  }
  return result;
}

DicingScheduler::DicingScheduler(std::chrono::milliseconds settle)
    : settle_(settle), thread_([this](std::stop_token stop) { run(stop); }) {}

DicingScheduler::~DicingScheduler() {
  thread_.request_stop();
  changed_.notify_all();
}

void DicingScheduler::ready(std::function<void()> callback) {
  const std::lock_guard lock(mutex_);
  ready_ = std::move(callback);
}

void DicingScheduler::submit(DicingBatch batch, bool immediate) {
  const std::lock_guard lock(mutex_);
  queued_ = std::move(batch);
  due_ = std::chrono::steady_clock::now() + (immediate ? std::chrono::milliseconds(0) : settle_);
  ++generation_;
  changed_.notify_all();
}

void DicingScheduler::cancel() {
  const std::lock_guard lock(mutex_);
  queued_.reset();
  finished_.reset();
  ++generation_;
}

std::optional<DicedBatch> DicingScheduler::take() {
  const std::lock_guard lock(mutex_);
  return std::exchange(finished_, std::nullopt);
}

bool DicingScheduler::busy() const {
  const std::lock_guard lock(mutex_);
  return queued_.has_value() || running_ || finished_.has_value();
}

void DicingScheduler::run(std::stop_token stop) {
  std::unique_lock lock(mutex_);
  while (!stop.stop_requested()) {
    if (!queued_) {
      changed_.wait(lock, stop, [this] { return queued_.has_value(); });
      continue;
    }
    // Wait for the view to settle: every newer submission moves the due time.
    if (std::chrono::steady_clock::now() < due_) {
      const auto due = due_;
      changed_.wait_until(lock, stop, due, [this, due] { return !queued_ || due_ != due; });
      continue;
    }
    auto batch = std::move(*queued_);
    queued_.reset();
    const auto generation = generation_;
    running_ = true;
    lock.unlock();
    std::optional<DicedBatch> result;
    try {
      result = dice_batch(batch);
    } catch (const std::exception&) {
      // A plan that cannot be built leaves the meshes undiced; the scene keeps its old ones.
      result = DicedBatch{batch.key, {}};
    }
    lock.lock();
    running_ = false;
    // A cancel or a newer batch while this one ran supersedes it.
    if (generation != generation_ || stop.stop_requested()) {
      continue;
    }
    finished_ = std::move(result);
    auto callback = ready_;
    lock.unlock();
    if (callback) {
      callback();
    }
    lock.lock();
  }
}

}  // namespace vecto::renderer::gltf
