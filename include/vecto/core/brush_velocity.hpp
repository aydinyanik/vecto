#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>

namespace vecto::core {

// Pointer speed along a stroke in screen pixels per second, for brush dynamics
// mapped to Velocity.
//
// Pointer samples carry arrival times, and they arrive in clumps: several within
// microseconds once the UI thread reaches them, then a gap. Speed between two
// neighbors therefore swings from near zero to many times the true value. Only a
// sample followed by a pause arrived on time, so speed is measured as the slope
// of travel over time through those samples.
//
// The speed handed to the brush eases toward that measurement along the stroke,
// by travel and not once per sample or time window, so each dab sees a slightly
// different speed and a mapped size or opacity changes without steps.
class BrushVelocity final {
 public:
  // A pointer sample `travel` screen pixels past the previous one, arriving at `time` seconds.
  void sample(double travel, double time) {
    if (!started_) {
      started_ = true;
      newest_ = {time, 0};
      steady_since_ = time;
      return;
    }
    // The previous sample arrived on time when a pause follows it, or when
    // samples have been streaming in without a pause.
    const bool paused = time - newest_.time >= kPause;
    if (paused || newest_.time - steady_since_ >= kStream) {
      timely_.push_back(newest_);
      steady_since_ = newest_.time;
      measure();
    }
    if (paused) steady_since_ = time;
    newest_ = {std::max(time, newest_.time), newest_.travel + std::max(travel, 0.0)};
  }

  // Eases the speed toward the measured one across `travel` screen pixels of
  // stroke and returns it. It settles in kSettle seconds of drawing, but never
  // within less stroke than a quarter of `diameter` (the brush diameter in
  // screen pixels): a width that changes faster than that reads as a notch.
  double advance(double travel, double diameter = 0) {
    if (!(travel > 0)) return value_;
    const double by_time = travel / (std::max(measured_, kSlowest) * kSettle);
    const double by_travel = travel / std::max(.25 * diameter, kShortestSettle);
    value_ += (measured_ - value_) * -std::expm1(-std::min(by_time, by_travel));
    return value_;
  }

  [[nodiscard]] double value() const noexcept { return value_; }

 private:
  struct Sample {
    double time{};
    double travel{};  // screen pixels since the stroke began
  };

  static constexpr double kPause = .0007;        // seconds without a sample that end a clump
  static constexpr double kStream = .004;        // seconds of unbroken samples between two timely ones
  static constexpr double kWindow = .04;         // seconds of timely samples behind a measurement
  static constexpr double kShortest = .004;      // seconds a measurement has to span
  static constexpr double kSettle = .03;         // seconds for the speed to close most of the way
  static constexpr double kShortestSettle = 4;   // screen pixels, for small brushes
  static constexpr double kSlowest = 1;          // screen pixels per second
  static constexpr double kFastest = 1000000;

  void measure() {
    const double latest = timely_.back().time;
    // One sample older than the window stays: after a pause it is the only
    // evidence of how slowly the pointer crossed it.
    while (timely_.size() > 2 && timely_[1].time < latest - kWindow) timely_.pop_front();
    std::size_t first = timely_.front().time < latest - kWindow ? 1 : 0;
    if (latest - timely_[first].time < kShortest) first = 0;
    if (latest - timely_[first].time < kShortest) return;

    const double count = static_cast<double>(timely_.size() - first);
    double mean_time{}, mean_travel{};
    for (std::size_t i = first; i < timely_.size(); ++i) {
      mean_time += (timely_[i].time - latest) / count;
      mean_travel += timely_[i].travel / count;
    }
    double covariance{}, variance{};
    for (std::size_t i = first; i < timely_.size(); ++i) {
      const double time = timely_[i].time - latest - mean_time;
      covariance += time * (timely_[i].travel - mean_travel);
      variance += time * time;
    }
    if (variance > 0) measured_ = std::clamp(covariance / variance, 0.0, kFastest);
  }

  std::deque<Sample> timely_;  // samples that arrived on time, oldest first
  Sample newest_{};
  double steady_since_{};      // the last timely sample or the end of the last pause, whichever is later
  double measured_{}, value_{};
  bool started_{};
};

}  // namespace vecto::core
