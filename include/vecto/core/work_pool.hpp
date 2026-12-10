#pragma once
// The process-wide pool for evaluation and geometry work. Its workers run on cores of the process
// CPU budget (CpuBudget), each taken while task groups have queued tasks and returned when none
// are left. Callers fork tasks in a WorkGroup and join with wait(); idle workers take tasks
// from every group, and a waiting thread runs its own group's, so groups nest without serializing
// or deadlocking. Each task runs under the CMYK converter its submitter had installed (ICC-008).
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <utility>

namespace vecto::core {

class CmykConverter;
struct InkTable;
class WorkPool;

// One fork/join scope with its own task queue. run() queues a task; wait() runs this group's queued
// tasks on the calling thread (never another group's, so a frame-critical wait is not delayed by
// unrelated work) and returns once every task ran, rethrowing the first task exception. Pool
// workers take tasks from every group in turn. Tasks may borrow the caller's stack: the group must
// be waited on before anything they borrow ends (the destructor waits, discarding exceptions).
class WorkGroup final {
 public:
  WorkGroup();
  explicit WorkGroup(WorkPool& pool);
  ~WorkGroup();
  WorkGroup(const WorkGroup&) = delete;
  WorkGroup& operator=(const WorkGroup&) = delete;

  template <class F>
  void run(F&& task) {
    run_task(std::function<void()>(std::forward<F>(task)));
  }
  void wait();

 private:
  friend class WorkPool;
  void run_task(std::function<void()> task);

  WorkPool& pool_;
  const CmykConverter* cmyk_;
  const InkTable* inks_;  // The submitter's named-ink table, like cmyk_.
  // Guarded by the pool's mutex.
  std::deque<std::function<void()>> queued_;
  std::size_t pending_{};
  bool listed_{};
  std::exception_ptr error_;
  std::condition_variable done_;
};

class WorkPool final {
 public:
  // The shared pool, started on first use.
  [[nodiscard]] static WorkPool& shared();
  WorkPool(const WorkPool&) = delete;
  WorkPool& operator=(const WorkPool&) = delete;
  ~WorkPool();

  // Threads that execute tasks: the workers plus the waiting caller.
  [[nodiscard]] std::size_t lanes() const noexcept;

 private:
  friend class WorkGroup;
  struct Impl;
  WorkPool();
  std::unique_ptr<Impl> impl_;
};

enum class WorkOrder { dynamic, stable };

// Runs task(i) for every i below count on the shared pool and returns when all ran. Small batches
// (count < 2 or work below 65536 units) and playback cache workers run serially in the caller.
// `stable` gives lane k the indices k, k + lanes, ...: similar-sized members keep their allocations
// on one thread. `dynamic` hands out indices one at a time.
void parallel_work(std::size_t count, std::size_t work, const std::function<void(std::size_t)>& task,
                   WorkOrder order = WorkOrder::dynamic);

}  // namespace vecto::core
