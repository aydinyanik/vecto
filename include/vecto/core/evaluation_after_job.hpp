#pragma once
// Work an evaluation job leaves for after its caller has the result (see EvaluationWorker). The
// evaluator is below the application layer, so the worker installs this per-thread sink.
#include <functional>
#include <utility>
#include <vector>

namespace vecto::core {

class EvaluationAfterJob final {
 public:
  // Inside a job on an evaluation thread, runs `work` once run() has returned to its caller and
  // before any later job, so it may not touch state the caller reads. Elsewhere it runs now.
  static void defer(std::function<void()> work) {
    if (sink_) sink_->push_back(std::move(work));
    else work();
  }
  // Evaluation thread: installs the list its worker runs after each job.
  static void install(std::vector<std::function<void()>>* sink) noexcept { sink_ = sink; }

 private:
  inline static thread_local std::vector<std::function<void()>>* sink_{};
};

}  // namespace vecto::core
