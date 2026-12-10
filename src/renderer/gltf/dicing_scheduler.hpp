#pragma once
// Runs Filament dicing off the engine and input threads (shader-graph.md SG-007, "When it
// reruns"). A scene submits the batch its current view needs; the batch waits until the view
// has settled (no newer submission for the settle time), is diced on this scheduler's thread,
// and `ready` is called there when the result can be taken. The scene keeps drawing its
// previous diced meshes until it takes the result, then swaps them in one frame.
#include "dicing_mesh.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace vecto::renderer::gltf {

struct DicingBatch final {
  std::uint64_t key{};
  DicingCameraView camera;
  std::vector<DicingRequest> meshes;
};

struct DicedBatch final {
  std::uint64_t key{};
  std::vector<DicedPrimitive> meshes;
};

[[nodiscard]] DicedBatch dice_batch(const DicingBatch&);

class DicingScheduler final {
 public:
  explicit DicingScheduler(std::chrono::milliseconds settle = std::chrono::milliseconds(200));
  ~DicingScheduler();
  DicingScheduler(const DicingScheduler&) = delete;
  DicingScheduler& operator=(const DicingScheduler&) = delete;
  // Called on the scheduler thread after a result becomes available.
  void ready(std::function<void()>);
  // Replaces any queued batch. `immediate` skips the settle wait (nothing diced is shown yet).
  void submit(DicingBatch, bool immediate);
  // Drops queued work and any untaken result.
  void cancel();
  [[nodiscard]] std::optional<DicedBatch> take();
  // A batch is queued, being diced, or finished and not yet taken.
  [[nodiscard]] bool busy() const;

 private:
  void run(std::stop_token);
  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  std::chrono::milliseconds settle_;
  std::optional<DicingBatch> queued_;
  std::chrono::steady_clock::time_point due_{};
  std::optional<DicedBatch> finished_;
  bool running_{};
  std::uint64_t generation_{};
  std::function<void()> ready_;
  std::jthread thread_;
};

}  // namespace vecto::renderer::gltf
