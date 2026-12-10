#pragma once

#include <array>
#include <cstdint>
#include <memory>

struct b2WorldDef;

namespace vecto::core {

// One persistent pool per simulation, shared by its cached worlds. Box2D calls
// enqueue/finish on the simulation owner; helpers have exclusive worker indices.
class Box2dTaskScheduler final {
 public:
  explicit Box2dTaskScheduler(unsigned worker_count = 0);
  ~Box2dTaskScheduler();
  void configure(b2WorldDef& world) noexcept;
  [[nodiscard]] unsigned worker_count() const noexcept;
  // Synchronous group of concurrently runnable tasks, including the owner lane.
  // Task zero runs on the owner. count must not exceed worker_count(); callbacks
  // may synchronize with each other without migrating the owner-only phases.
  using ParallelTask = void (*)(unsigned task_index, void* context) noexcept;
  void run_tasks(unsigned count, ParallelTask task, void* context);
  // Restore serial task/range order for application-owned pre-solve contacts.
  using CallbackOrder = std::array<std::uint64_t, 3>;
  [[nodiscard]] static CallbackOrder callback_order(std::uint64_t serial_index) noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace vecto::core
