#include "box2d_task_scheduler.hpp"
#include "vecto/core/playback_cache.hpp"
#include <box2d/types.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace vecto::core {
namespace {
thread_local Box2dTaskScheduler::CallbackOrder current_callback_order{};
}

Box2dTaskScheduler::CallbackOrder Box2dTaskScheduler::callback_order(std::uint64_t serial_index) noexcept {
  if (!current_callback_order[0]) return {0, 0, serial_index};
  auto result = current_callback_order;
  ++current_callback_order[2];
  return result;
}

struct Box2dTaskScheduler::Impl {
  struct Task {
    b2TaskCallback* callback{};
    void* context{};
    int remaining{};
    bool active{};
    std::uint64_t sequence{};
  };
  struct Job { Task* task; int begin, end; };
  // Box2D accepts at most 64 lanes. Lane zero is the simulation owner.
  PlaybackCpuLease cpus;
  unsigned worker_count;
  std::uint64_t next_sequence{1};
  std::mutex mutex;
  std::condition_variable ready, finished;
  bool stopping{};
  std::deque<Job> jobs;
  // Handles remain stable until finish, including jobs completed by helpers.
  // Reused storage is bounded by Box2D's outstanding tasks (worker count + stages).
  std::vector<std::unique_ptr<Task>> tasks;
  std::vector<std::thread> workers;

  explicit Impl(unsigned count)
      // Tiny repeated soft-body steps do not amortize waking every core on
      // large hosts. Keep the default pool to eight lanes, including its owner.
      : cpus(PlaybackCache::instance().reserve_cpus(std::clamp(count ? count :
            std::min(std::thread::hardware_concurrency(), 8u), 1u, 64u)-1)), worker_count(cpus.count+1) {
    try {
      for (unsigned lane = 1; lane < worker_count; ++lane)
        workers.emplace_back([this, lane] { run(lane); });
    } catch (...) {
      shutdown();
      throw;
    }
  }
  ~Impl() { shutdown(); }
  void shutdown() {
    { std::lock_guard lock(mutex); stopping = true; }
    ready.notify_all();
    for (auto& worker : workers) worker.join();
  }
  void execute(Job job, unsigned lane) {
    const auto previous_order = current_callback_order;
    current_callback_order = {job.task->sequence, std::uint64_t(job.begin), 0};
    job.task->callback(job.begin, job.end, lane, job.task->context);
    current_callback_order = previous_order;
    bool complete;
    { std::lock_guard lock(mutex); complete = --job.task->remaining == 0; }
    if (complete) finished.notify_one();
  }
  void run(unsigned lane) {
    std::unique_lock lock(mutex);
    for (;;) {
      ready.wait(lock, [this] { return stopping || !jobs.empty(); });
      if (stopping) return;
      const auto job = jobs.front(); jobs.pop_front();
      lock.unlock(); execute(job, lane); lock.lock();
    }
  }
  void* enqueue(b2TaskCallback* callback, int count, int minimum, void* context) {
    if (worker_count == 1) { callback(0, count, 0, context); return nullptr; }
    const int chunks = std::min(int(worker_count), std::max(1, count / std::max(1, minimum)));
    std::unique_lock lock(mutex);
    auto slot = std::ranges::find_if(tasks, [](const auto& task) { return !task->active; });
    if (slot == tasks.end()) { tasks.push_back(std::make_unique<Task>()); slot = std::prev(tasks.end()); }
    auto* task = slot->get();
    *task = {callback, context, chunks, true, next_sequence++};
    int begin = 0;
    for (int i = 0; i < chunks; ++i) {
      const int end = begin + count / chunks + (i < count % chunks ? 1 : 0);
      jobs.push_back({task, begin, end}); begin = end;
    }
    lock.unlock();
    if (chunks == 1) ready.notify_one(); else ready.notify_all();
    // Even singleton tasks must be asynchronous: Box2D enqueues one solver
    // task per lane before finishing any, and those tasks synchronize together.
    return task;
  }
  void finish(Task& task) {
    std::unique_lock lock(mutex);
    while (task.remaining) {
      if (jobs.empty()) finished.wait(lock, [&] { return task.remaining == 0 || !jobs.empty(); });
      else {
        const auto job = jobs.front(); jobs.pop_front();
        lock.unlock(); execute(job, 0); lock.lock();
      }
    }
    task.active = false;
  }
};

Box2dTaskScheduler::Box2dTaskScheduler(unsigned worker_count) : impl_(std::make_unique<Impl>(worker_count)) {}
Box2dTaskScheduler::~Box2dTaskScheduler() = default;
unsigned Box2dTaskScheduler::worker_count() const noexcept { return impl_->worker_count; }
void Box2dTaskScheduler::run_tasks(unsigned count, ParallelTask task, void* context) {
  if (count > worker_count()) throw std::invalid_argument("Task group exceeds scheduler capacity");
  if (!count) return;
  if (count == 1) { task(0, context); return; }
  struct Group { ParallelTask task; void* context; } group{task, context};
  // Reserve task zero for the owner; shared application phases must not migrate
  // between helpers. All helper jobs are runnable before entering the owner task.
  auto* handle = impl_->enqueue([](int begin, int end, unsigned, void* value) {
    const auto& group = *static_cast<Group*>(value);
    for (int i = begin; i < end; ++i) group.task(unsigned(i + 1), group.context);
  }, int(count - 1), 1, &group);
  task(0, context);
  if (handle) impl_->finish(*static_cast<Impl::Task*>(handle));
}
void Box2dTaskScheduler::configure(b2WorldDef& world) noexcept {
  world.workerCount = int(impl_->worker_count);
  world.userTaskContext = impl_.get();
  world.enqueueTask = [](b2TaskCallback* task, int count, int minimum, void* context, void* scheduler) -> void* {
    return static_cast<Impl*>(scheduler)->enqueue(task, count, minimum, context);
  };
  world.finishTask = [](void* task, void* scheduler) {
    if (task) static_cast<Impl*>(scheduler)->finish(*static_cast<Impl::Task*>(task));
  };
}

}  // namespace vecto::core
