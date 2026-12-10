#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>
#ifdef __linux__
#include <time.h>
#endif

namespace vecto::application {

// Opt-in fixture data. Job mutex protects collection; JSON/correlation stays on
// the caller after measurement. A generation and phase identify an actual result,
// never a queued notification (which may coalesce several publications).
struct MotionPathJobTrace final {
  struct ResultKey final {
    std::uint64_t generation{};
    bool refined{};
    friend bool operator==(const ResultKey&, const ResultKey&) = default;
  };
  struct Event final {
    std::uint64_t generation{};
    int phase{-1}; // -1: whole request, 0: preview, 1: refinement
    const char* stage{};
    std::int64_t time_ns{};
    std::int64_t thread_cpu_ns{-1}; // Compare only events from the same thread.
  };
  struct Resolve final {
    std::uint64_t generation{};
    int phase{-1};
    std::size_t owner_index{};
    std::int64_t begin_ns{}, end_ns{}, thread_cpu_ns{-1};
    std::array<std::int64_t, 4> stage_end_ns{};
    std::uint64_t builds{}, probes{}, evaluations{}, shared_hits{};
  };
  static constexpr std::size_t capacity = 4096;
  static std::int64_t now_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
  }
  static std::int64_t thread_cpu_ns() {
#ifdef __linux__
    timespec time{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0)
      return static_cast<std::int64_t>(time.tv_sec) * 1000000000 + time.tv_nsec;
#endif
    return -1;
  }
  std::vector<Event> events;
  std::vector<Resolve> resolves;
  bool overflow{};
};

} // namespace vecto::application
