#include "vecto/core/evaluation_worker.hpp"
#include "vecto/core/evaluation_after_job.hpp"

#include <vector>

namespace vecto::core {

EvaluationWorker::EvaluationWorker() {
  std::unique_lock lock(mutex_);
  thread_ = std::jthread([this] {
    std::unique_lock work(mutex_);
    id_ = std::this_thread::get_id();
    std::vector<std::function<void()>> after;
    EvaluationAfterJob::install(&after);
    done_.notify_all();
    for (;;) {
      wake_.wait(work, [this] { return stopping_ || job_ || posted_; });
      if (stopping_) return;
      const bool synchronous = job_ != nullptr;
      std::function<void()> posted;
      if (!synchronous) posted = std::exchange(posted_, nullptr);
      const auto* job = synchronous ? job_ : &posted;
      running_ = true;
      work.unlock();
      std::exception_ptr error;
      try {
        (*job)();
      } catch (...) {
        error = std::current_exception();
      }
      posted = nullptr;  // release the job's inputs on the evaluation thread
      work.lock();
      running_ = !after.empty();  // the next job waits for the job's after_job work
      after_running_ = running_;
      if (synchronous) {
        job_ = nullptr;
        error_ = std::move(error);
        finished_ = true;
      } else if (error && !posted_error_) {
        posted_error_ = std::move(error);
      }
      done_.notify_all();
      if (after.empty()) continue;
      work.unlock();
      std::exception_ptr after_error;
      for (auto& item : after) {
        try {
          item();
        } catch (...) {
          if (!after_error) after_error = std::current_exception();
        }
      }
      after.clear();
      work.lock();
      running_ = false;
      after_running_ = false;
      if (after_error && !posted_error_) posted_error_ = std::move(after_error);
      done_.notify_all();
    }
  });
  done_.wait(lock, [this] { return id_ != std::thread::id{}; });
}

EvaluationWorker::~EvaluationWorker() {
  {
    const std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
}

void EvaluationWorker::rethrow_posted(std::unique_lock<std::mutex>& lock) {
  if (auto error = std::exchange(posted_error_, nullptr)) {
    lock.unlock();
    std::rethrow_exception(error);
  }
}

void EvaluationWorker::run(const std::function<void()>& job) {
  if (std::this_thread::get_id() == id_) {
    job();
    return;
  }
  std::unique_lock lock(mutex_);
  // One caller at a time: the editor's single-threaded UI. The running job finishes first, so
  // publications stay in request order; a posted job that has not started is superseded.
  done_.wait(lock, [this] { return !job_ && !running_; });
  posted_ = nullptr;
  rethrow_posted(lock);
  job_ = &job;
  finished_ = false;
  wake_.notify_one();
  done_.wait(lock, [this] { return finished_; });
  finished_ = false;
  if (auto error = std::exchange(error_, nullptr)) {
    lock.unlock();
    std::rethrow_exception(error);
  }
}

void EvaluationWorker::post(std::function<void()> job) {
  {
    const std::scoped_lock lock(mutex_);
    posted_ = std::move(job);
  }
  wake_.notify_one();
}

bool EvaluationWorker::wait_idle() {
  if (std::this_thread::get_id() == id_) return false;
  std::unique_lock lock(mutex_);
  const bool waited = running_ || posted_ || job_;
  done_.wait(lock, [this] { return !running_ && !posted_ && !job_; });
  rethrow_posted(lock);
  return waited;
}

bool EvaluationWorker::idle() {
  const std::scoped_lock lock(mutex_);
  return !running_ && !posted_ && !job_;
}

bool EvaluationWorker::producing() {
  const std::scoped_lock lock(mutex_);
  return (running_ && !after_running_) || posted_ || job_;
}

}  // namespace vecto::core
