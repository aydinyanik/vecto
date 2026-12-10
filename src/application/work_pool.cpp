#include "vecto/core/work_pool.hpp"

#include "vecto/core/color.hpp"
#include "vecto/core/cpu_budget.hpp"
#include "vecto/core/playback_cache.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

namespace vecto::core {

struct WorkPool::Impl final {
  CpuBudget& budget = CpuBudget::shared();
  std::mutex mutex;  // guards everything below and every group's queue, count and error
  std::condition_variable idle;   // workers without queued tasks
  std::condition_variable cores;  // workers with queued tasks waiting for a free core
  std::deque<WorkGroup*> ready;   // groups with queued tasks, served in turn
  bool stopping{};
  std::atomic<unsigned> waiting{};  // workers with queued tasks waiting for a free core
  std::shared_ptr<void> watch;      // released before the condition variables and `mutex`
  std::vector<std::jthread> workers;

  void unlist(WorkGroup& group) {
    if (!group.listed_) return;
    group.listed_ = false;
    std::erase(ready, &group);
    settle();
  }
  // Workers waiting for a core count as demand only while tasks are queued: once the queues are
  // empty (a waiting caller ran the last task) they must stop counting, or background cache jobs
  // would keep leaving cores free for them. Under the mutex.
  void settle() {
    if (ready.empty() && waiting.load()) cores.notify_all();
  }
  void execute(WorkGroup& group, std::function<void()>& task) noexcept {
    // The submitter's CMYK conversion, as if the task ran on its thread.
    const auto* previous = std::exchange(detail::active_cmyk_converter, group.cmyk_);
    const auto* previous_inks = std::exchange(detail::active_ink_table, group.inks_);
    std::exception_ptr error;
    try {
      task();
    } catch (...) {
      error = std::current_exception();
    }
    detail::active_cmyk_converter = previous;
    detail::active_ink_table = previous_inks;
    task = nullptr;  // release captures before the group can end
    const std::scoped_lock lock(mutex);
    if (error && !group.error_) group.error_ = std::move(error);
    // A waiter returns (and may destroy the group) only after this lock is released.
    if (--group.pending_ == 0) group.done_.notify_all();
  }
  // A worker holds one core of the CPU budget while groups have queued tasks and returns it when
  // none are left. Without a free core it waits, counted as demand: background playback cache
  // jobs then leave the next released cores to it, and the group's waiting caller runs the tasks
  // meanwhile. When it stops counting, waiting cache jobs are told outside the mutex.
  void work() {
    std::unique_lock lock(mutex);
    bool held{}, counted{};
    unsigned dropped{};  // demand given back under the mutex, announced after it
    const auto count = [&](bool on) {
      if (on == counted) return;
      counted = on;
      if (on) ++waiting;
      else --waiting;
      budget.add_demand(on ? 1 : -1);
      if (!on) ++dropped;
    };
    // Never under the pool mutex: release() and notify() wake waiting workers through it.
    const auto give_back = [&] {
      held = false;
      lock.unlock();
      budget.release(1);
      lock.lock();
    };
    const auto announce = [&] {
      const auto cores = std::exchange(dropped, 0u);
      lock.unlock();
      budget.notify(cores);
      lock.lock();
    };
    for (;;) {
      if (stopping) break;
      if (ready.empty()) {
        count(false);
        if (held) give_back();
        else if (dropped) announce();
        else idle.wait(lock);
        continue;
      }
      if (!held) {
        if (budget.acquire(1)) {
          held = true;
          count(false);
          dropped = 0;  // it holds the core it counted for: nothing became usable for others
        } else {
          // Counted before acquire() is tried again: a release either finds the count (and wakes
          // this worker) or frees the core that the retry takes.
          if (counted) cores.wait(lock);
          else count(true);
          continue;
        }
      }
      auto* group = ready.front();
      ready.pop_front();
      auto task = std::move(group->queued_.front());
      group->queued_.pop_front();
      if (group->queued_.empty()) group->listed_ = false;
      else ready.push_back(group);  // the next task goes to the next group
      settle();
      lock.unlock();
      execute(*group, task);
      lock.lock();
    }
    count(false);
    if (held) give_back();
    if (dropped) announce();
  }
};

WorkPool& WorkPool::shared() {
  static WorkPool pool;
  return pool;
}

WorkPool::WorkPool() : impl_(std::make_unique<Impl>()) {
  auto& impl = *impl_;
  impl.watch = impl.budget.watch([&impl](unsigned cores) {
    { const std::scoped_lock lock(impl.mutex); }
    // One waiting worker per usable core (each retries acquire() and waits again without one).
    if (cores >= impl.waiting.load()) impl.cores.notify_all();
    else for (unsigned i = 0; i < cores; ++i) impl.cores.notify_one();
  }, impl.waiting);
  // Workers run only on cores they take from the budget while tasks are queued.
  const auto workers = std::clamp(impl.budget.cores(), 1u, 16u) - 1;
  for (unsigned i = 0; i < workers; ++i) impl.workers.emplace_back([&impl](std::stop_token) { impl.work(); });
}

WorkPool::~WorkPool() {
  {
    const std::scoped_lock lock(impl_->mutex);
    impl_->stopping = true;
  }
  impl_->idle.notify_all();
  impl_->cores.notify_all();
  impl_->workers.clear();
  impl_->watch.reset();
}

std::size_t WorkPool::lanes() const noexcept { return impl_->workers.size() + 1; }

WorkGroup::WorkGroup() : WorkGroup(WorkPool::shared()) {}
WorkGroup::WorkGroup(WorkPool& pool)
    : pool_(pool), cmyk_(detail::active_cmyk_converter), inks_(detail::active_ink_table) {}

WorkGroup::~WorkGroup() {
  try {
    wait();
  } catch (...) {
  }
}

void WorkGroup::run_task(std::function<void()> task) {
  auto& impl = *pool_.impl_;
  {
    const std::scoped_lock lock(impl.mutex);
    queued_.push_back(std::move(task));
    ++pending_;
    if (!listed_) {
      listed_ = true;
      impl.ready.push_back(this);
    }
  }
  impl.idle.notify_one();
  done_.notify_one();  // a waiter of this group may take it
}

void WorkGroup::wait() {
  auto& impl = *pool_.impl_;
  std::unique_lock lock(impl.mutex);
  for (;;) {
    done_.wait(lock, [&] { return pending_ == 0 || !queued_.empty(); });
    if (queued_.empty()) break;
    // Newest first: it is the most likely to be still in cache.
    auto task = std::move(queued_.back());
    queued_.pop_back();
    if (queued_.empty()) impl.unlist(*this);
    lock.unlock();
    impl.execute(*this, task);
    lock.lock();
  }
  if (auto error = std::exchange(error_, nullptr)) {
    lock.unlock();
    std::rethrow_exception(error);
  }
}

void parallel_work(std::size_t count, std::size_t work, const std::function<void(std::size_t)>& task, WorkOrder order) {
  // Playback cache workers already hold their own CPU lease: fanning out would multiply it.
  const auto lanes = count < 2 || work < 65536 || PlaybackCache::on_worker()
      ? 1 : std::min(count, WorkPool::shared().lanes());
  if (lanes < 2) {
    for (std::size_t i = 0; i < count; ++i) task(i);
    return;
  }
  std::atomic<std::size_t> next{};
  std::atomic<bool> failed{};
  const auto lane = [&](std::size_t k) {
    try {
      if (order == WorkOrder::stable) {
        for (auto i = k; i < count && !failed.load(std::memory_order_relaxed); i += lanes) task(i);
      } else {
        for (auto i = next.fetch_add(1); i < count && !failed.load(std::memory_order_relaxed); i = next.fetch_add(1))
          task(i);
      }
    } catch (...) {
      failed = true;
      throw;
    }
  };
  WorkGroup group;
  for (std::size_t k = 1; k < lanes; ++k) group.run([&lane, k] { lane(k); });
  std::exception_ptr error;
  try {
    lane(0);
  } catch (...) {
    error = std::current_exception();
  }
  group.wait();
  if (error) std::rethrow_exception(error);
}

}  // namespace vecto::core
