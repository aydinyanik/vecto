#pragma once

#include <chrono>
#include <cstdint>
#ifdef __linux__
#include <time.h>
#endif

namespace vecto::renderer {

// Optional common-clock boundaries for correlation outside the timed workload.
// CPU time covers the timed call wrapper, not GPU work or driver-internal stages.
struct RenderStageSpan final {
  std::int64_t begin_ns{}, end_ns{};
  std::int64_t thread_cpu_ns{-1};
};

// Optional CPU wall-time diagnostics. Stages can include deferred Skia work;
// these are neither GPU execution times nor input-to-present measurements.
struct RenderStageTimings final {
  bool enabled{};
  double prepare_ms{};
  double display_ms{};
  double motion_lines_ms{};
  // Separate opt-in: trajectory path preparation and single-path submission.
  // These scopes follow the same rendering path as stage-only timing.
  bool motion_line_attribution_enabled{};
  double motion_line_prepare_ms{};
  double motion_line_submit_ms{};
  std::uint64_t motion_line_cache_hits{}, motion_line_cache_misses{};
  std::uint64_t motion_line_cache_entries{}, motion_line_cache_bytes{};
  std::uint64_t motion_line_segments{};
  std::uint64_t motion_line_chunks{};
  std::uint64_t motion_line_straight_chunks{};
  std::uint64_t motion_line_draws{};
  std::uint64_t motion_line_batches{};
  double motion_markers_ms{};
  double flush_ms{};
  double present_ms{};
  RenderStageSpan acquire_image, flush_submit, flush_commands, submit_commands, queue_present, signal_frame_fence;
};

class RenderStageTimer final {
 public:
  explicit RenderStageTimer(double* destination, RenderStageSpan* span = nullptr)
      : destination_(destination), span_(span) {
    if (destination_ || span_) start_ = std::chrono::steady_clock::now();
    if (span_) start_cpu_ns_ = thread_cpu_ns();
  }
  ~RenderStageTimer() {
    if (!destination_ && !span_) return;
    const auto end = std::chrono::steady_clock::now();
    if (destination_) *destination_ += std::chrono::duration<double, std::milli>(end - start_).count();
    if (span_) {
      const auto end_cpu_ns = thread_cpu_ns();
      span_->begin_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(start_.time_since_epoch()).count();
      span_->end_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end.time_since_epoch()).count();
      span_->thread_cpu_ns = start_cpu_ns_ >= 0 && end_cpu_ns >= start_cpu_ns_ ? end_cpu_ns - start_cpu_ns_ : -1;
    }
  }
  RenderStageTimer(const RenderStageTimer&) = delete;
  RenderStageTimer& operator=(const RenderStageTimer&) = delete;

 private:
  static std::int64_t thread_cpu_ns() {
#ifdef __linux__
    timespec time{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0)
      return static_cast<std::int64_t>(time.tv_sec) * 1000000000 + time.tv_nsec;
#endif
    return -1;
  }
  double* destination_{};
  RenderStageSpan* span_{};
  std::int64_t start_cpu_ns_{-1};
  std::chrono::steady_clock::time_point start_{};
};

}  // namespace vecto::renderer
