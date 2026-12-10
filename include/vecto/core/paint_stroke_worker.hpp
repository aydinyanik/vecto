#pragma once
#include "vecto/core/paint_layer_stroke.hpp"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace vecto::core {

// Runs a Paint Layer stroke's full-resolution kernel off the UI thread. The UI
// submits dabs without waiting and takes whatever tiles the worker published
// last; the kernel keeps pace during the stroke, so pen-up only drains the few
// dabs still queued. Results equal a synchronous PaintLayerStroke given the same
// ops in the same order.
class PaintStrokeWorker final {
 public:
  // `published` runs on the worker thread after each publication; it must only
  // schedule work (for example post a queued call to the UI thread).
  PaintStrokeWorker(PaintTileMap base, PaintPixelFormat format, PaintStrokeSettings settings,
                    std::function<void()> published);
  ~PaintStrokeWorker();
  PaintStrokeWorker(const PaintStrokeWorker&) = delete;
  PaintStrokeWorker& operator=(const PaintStrokeWorker&) = delete;

  void submit(std::vector<PaintStrokeOp> ops);
  // The latest publication not yet taken, if any.
  [[nodiscard]] std::optional<PaintTileMap> take_published();
  // Drains queued dabs and returns the final tiles, emptied tiles removed.
  [[nodiscard]] PaintTileMap finish();
  // Waits until dabs submitted so far have published at least once; no-op without dabs.
  void wait_for_publication();
  // Like finish(), without waiting: the final tiles are worked out on the worker,
  // which then calls `done` on its thread. Collect them with take_finished().
  void finish_in_background(std::function<void()> done);
  [[nodiscard]] PaintTileMap take_finished();
  // Every op submitted so far, kept for a mode that can run its stroke again (Spot Healing).
  [[nodiscard]] const std::vector<PaintStrokeOp>& submitted() const noexcept { return submitted_; }
  [[nodiscard]] bool heal_found_no_sources() const noexcept { return stroke_.heal_found_no_sources(); }

 private:
  void run(std::stop_token stop);

  PaintLayerStroke stroke_;
  std::function<void()> published_callback_;
  std::mutex mutex_;
  std::condition_variable_any wake_, idle_;
  std::vector<PaintStrokeOp> queue_;
  std::optional<PaintTileMap> latest_;
  bool busy_{}, finishing_{};
  bool keeps_ops_{};
  bool any_submitted_{}, any_published_{};
  std::vector<PaintStrokeOp> submitted_;
  std::function<void()> done_;
  PaintTileMap finished_;
  std::atomic<bool> cancel_{};
  std::jthread thread_;
};

}  // namespace vecto::core
