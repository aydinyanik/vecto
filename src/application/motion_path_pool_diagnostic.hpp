#pragma once

#include "vecto/platform/environment.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <memory_resource>
#include <mutex>
#include <string_view>

namespace vecto::application {

// Opt-in, process-local CSV sink. Diagnostic I/O is outside the measured lifetime.
// Only upstream requests are metered: these are not CRT heap or private bytes.
class MotionPathPoolDiagnostic final : public std::pmr::memory_resource {
 public:
  static bool enabled() { return sink().output.is_open(); }
  static std::pmr::pool_options pool_options() { return sink().options; }
  MotionPathPoolDiagnostic(std::uint64_t generation, bool preview)
      : generation_(generation), preview_(preview), start_(Clock::now()) {}
  ~MotionPathPoolDiagnostic() override {
    const auto us = std::chrono::duration<double, std::micro>(Clock::now() - start_).count();
    auto& destination = sink();
    std::lock_guard lock(destination.mutex);
    destination.output << generation_ << ',' << preview_ << ',' << observed_ << ','
        << cancelled_ << ',' << retained_ << ',' << evaluations_ << ',' << hits_ << ','
        << calls_ << ',' << total_ << ',' << peak_ << ',' << live_before_release_ << ','
        << live_ << ',' << us << ',' << destination.options.max_blocks_per_chunk << ','
        << effective_options_.max_blocks_per_chunk << ','
        << effective_options_.largest_required_pool_block << '\n';
    destination.output.flush();
  }
  void observe(std::size_t retained, std::uint64_t evaluations, std::uint64_t hits,
      bool cancelled, std::pmr::pool_options effective_options) noexcept {
    retained_ = retained; evaluations_ = evaluations; hits_ = hits;
    cancelled_ = cancelled; observed_ = true; live_before_release_ = live_;
    effective_options_ = effective_options;
  }

 private:
  using Clock = std::chrono::steady_clock;
  struct Sink final {
    std::mutex mutex;
    std::ofstream output;
    std::pmr::pool_options options{};
    Sink() {
      if (const auto path = vecto::platform::environment_value("VECTO_MOTION_PATH_POOL_CSV"); path && !path->empty()) {
        output.open(*path);
        // One evidence-backed candidate, active only with an open diagnostic sink.
        if (output.is_open()) {
          if (const auto candidate = vecto::platform::environment_value("VECTO_MOTION_PATH_POOL_CANDIDATE");
              candidate && *candidate == "1024") options.max_blocks_per_chunk = 1024;
        }
        output << "generation,preview,observed,cancelled,retained,evaluations,hits,"
            "upstream_calls,upstream_total_bytes,upstream_peak_bytes,"
            "upstream_before_release_bytes,upstream_after_release_bytes,lifetime_us,"
            "requested_max_blocks_per_chunk,effective_max_blocks_per_chunk,"
            "effective_largest_required_pool_block\n";
      }
    }
  };
  static Sink& sink() { static Sink value; return value; }
  void* do_allocate(std::size_t bytes, std::size_t alignment) override {
    void* result = upstream_->allocate(bytes, alignment);
    ++calls_; total_ += bytes; live_ += bytes; peak_ = std::max(peak_, live_);
    return result;
  }
  void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
    upstream_->deallocate(pointer, bytes, alignment); live_ -= bytes;
  }
  bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
    return this == &other;
  }
  std::pmr::memory_resource* upstream_{std::pmr::get_default_resource()};
  std::uint64_t generation_{};
  bool preview_{}, observed_{}, cancelled_{};
  Clock::time_point start_;
  std::size_t retained_{}, calls_{}, total_{}, peak_{}, live_{}, live_before_release_{};
  std::uint64_t evaluations_{}, hits_{};
  std::pmr::pool_options effective_options_{};
};

}  // namespace vecto::application
