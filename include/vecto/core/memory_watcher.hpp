#pragma once
// PASS-002: one watcher of the machine's memory, shared by everything that holds data it can make again.
#include "vecto/core/system_memory.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

namespace vecto::core {

// One look at the machine.
struct MemoryReading final {
  SystemMemory memory{};
  // Bytes the kernel took from programs since the previous look, which they then read back from swap.
  std::uint64_t reclaimed{};
};

// What a holder keeping `margin` bytes available gives back for this reading. Disk cache counts as room
// and the kernel dropping it costs little, so only memory taken from programs asks for more than the margin.
[[nodiscard]] std::uint64_t memory_to_release(const MemoryReading& reading, std::uint64_t margin);

// Reads memory every 50 ms and asks holders to give back what the reading calls for. Source frames answer
// first, since a file gives them back; the playback cache gets what they could not cover.
class MemoryWatcher final {
 public:
  enum class Holder { source_frames, playback_cache };
  // Gives back up to `bytes` and returns what it gave. Zero asks a holder to recompute its limit from
  // latest(). Runs on the watcher's thread: it must not wait for frame decoding or rendering.
  using Release = std::function<std::uint64_t(std::uint64_t bytes)>;
  using Subscription = std::shared_ptr<void>;

  [[nodiscard]] static MemoryWatcher& instance();
  // A watcher with no thread, for tests: each tick() takes one reading from `read`.
  explicit MemoryWatcher(std::function<MemoryReading()> read);
  ~MemoryWatcher();
  MemoryWatcher(const MemoryWatcher&) = delete;
  MemoryWatcher& operator=(const MemoryWatcher&) = delete;

  // A holder asked to release until the subscription ends, which waits for a release in progress.
  // The caller must not hold a lock its `release` takes.
  [[nodiscard]] Subscription subscribe(Holder holder, Release release);
  // The latest reading, with no system call. Once the kernel has taken a noticeable amount from programs,
  // disk cache stops counting as room for a few seconds, so what was given back is not filled again at once.
  [[nodiscard]] SystemMemory latest() const;
  void tick();

 private:
  struct Started final {};
  MemoryWatcher(Started, std::function<MemoryReading()> read);
  struct Subscriber final {
    std::uint64_t id{};
    Holder holder{};
    Release release;
  };
  void run(std::stop_token stop);

  std::function<MemoryReading()> read_;
  mutable std::mutex latest_mutex_;
  SystemMemory latest_{};
  std::mutex subscribers_mutex_;
  std::vector<Subscriber> subscribers_;  // Source frames first.
  std::uint64_t next_id_{};
  std::uint64_t notified_available_{};
  std::uint64_t reclaimed_unanswered_{};
  std::optional<std::chrono::steady_clock::time_point> disk_cache_excluded_until_;
  std::jthread thread_;  // Last: it uses the members above.
};

}  // namespace vecto::core
