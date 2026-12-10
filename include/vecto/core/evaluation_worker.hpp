#pragma once
// The thread the editor's evaluation runs on (architecture plan step 31). It owns no evaluation
// state: jobs carry their inputs, and only one job runs at a time, so the evaluator is never used
// by two threads at once. run() waits for its job; post() does not, and a later post replaces a job
// that has not started (the latest request wins). A job submitted from the evaluation thread
// itself runs inline. Work a job defers (EvaluationAfterJob) runs after run() has returned and
// before the next job; idle() and wait_idle() include it.
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace vecto::core {

class EvaluationWorker final {
 public:
  EvaluationWorker();
  ~EvaluationWorker();
  EvaluationWorker(const EvaluationWorker&) = delete;
  EvaluationWorker& operator=(const EvaluationWorker&) = delete;

  // Runs `job` on the evaluation thread after the running job, discarding a posted job that has not
  // started (`job` supersedes it), and returns when it has finished, rethrowing its exception.
  void run(const std::function<void()>& job);
  // Queues `job` without waiting, replacing a posted job that has not started. A posted job's
  // exception is kept and rethrown by the next run() or wait_idle().
  void post(std::function<void()> job);
  // Waits until no job is running or posted. Returns whether it had to wait.
  bool wait_idle();
  [[nodiscard]] bool idle();
  // Whether a job is running or posted; unlike !idle(), a finished job's after_job work
  // (EvaluationAfterJob) does not count, because it produces no frame.
  [[nodiscard]] bool producing();

 private:
  void rethrow_posted(std::unique_lock<std::mutex>& lock);

  std::mutex mutex_;
  std::condition_variable wake_, done_;
  const std::function<void()>* job_{};  // a run() job
  std::function<void()> posted_;
  bool running_{};
  bool after_running_{};  // running_ is held only by after_job work
  bool finished_{};
  bool stopping_{};
  std::exception_ptr error_, posted_error_;
  std::thread::id id_;
  std::jthread thread_;
};

}  // namespace vecto::core
