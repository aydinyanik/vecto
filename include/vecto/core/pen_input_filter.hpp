#pragma once
#include "vecto/core/brush.hpp"

#include <algorithm>
#include <cmath>
#include <deque>

namespace vecto::core {

// Live pen input processing for a brush's BrushPenInput, applied as samples
// arrive (Pencil, Paint Layers and the brush test pad). Every stage is time
// based, so results do not depend on the device's report rate, and each one
// passes samples through untouched at amount 0: no added latency.
//   pressure: response curve, then exponential smoothing
//   position: Stabilization (moving average over a time window), then
//             StreamLine (exponential lag behind the pen)
// The processed samples are the stroke's input; nothing is re-filtered later.
class PenInputFilter final {
 public:
  struct Sample {
    Point position;
    double pressure{1};
    double time{};  // seconds
  };
  // Pressure-curve exponent: positive response is softer (p^0.25 at 1), negative firmer (p^4 at -1).
  [[nodiscard]] static double response(double pressure, double amount) noexcept {
    pressure = std::clamp(pressure, 0., 1.);
    if (amount == 0) return pressure;
    return std::pow(pressure, std::exp2(-2 * std::clamp(amount, -1., 1.)));
  }
  // Longest smoothing time constants and stabilization window, in seconds.
  static constexpr double kPressureTime = .12, kStreamLineTime = .25, kStabilizationWindow = .25;

  PenInputFilter() = default;
  explicit PenInputFilter(const BrushPenInput& settings) : settings_(settings) {}
  [[nodiscard]] bool passthrough() const noexcept {
    return settings_.streamline <= 0 && settings_.stabilization <= 0 &&
        settings_.pressure_smoothing <= 0 && settings_.pressure_response == 0;
  }
  // `pressure_available` false leaves pressure alone (mouse input stays at 1).
  Sample apply(Sample raw, bool pressure_available = true) {
    if (pressure_available) raw.pressure = response(raw.pressure, settings_.pressure_response);
    if (!started_) {
      started_ = true;
      last_ = raw;
      window_.assign(1, raw);
      return raw;
    }
    const double dt = std::max(raw.time - last_.time, 1e-4);
    Sample out = raw;
    if (pressure_available && settings_.pressure_smoothing > 0)
      out.pressure = std::lerp(last_.pressure, raw.pressure, blend(settings_.pressure_smoothing, kPressureTime, dt));
    if (settings_.stabilization > 0) {
      const double window = kStabilizationWindow * std::clamp(settings_.stabilization, 0., 1.);
      window_.push_back(raw);
      while (window_.size() > 1 && window_.front().time < raw.time - window) window_.pop_front();
      Point sum{};
      for (const auto& sample : window_) { sum.x += sample.position.x; sum.y += sample.position.y; }
      out.position = {sum.x / double(window_.size()), sum.y / double(window_.size())};
    }
    if (settings_.streamline > 0) {
      const double k = blend(settings_.streamline, kStreamLineTime, dt);
      out.position = {std::lerp(last_.position.x, out.position.x, k), std::lerp(last_.position.y, out.position.y, k)};
    }
    last_ = out;
    return out;
  }

 private:
  // Squared amount: the low end of the slider stays fine-grained.
  [[nodiscard]] static double blend(double amount, double longest, double dt) noexcept {
    const double a = std::clamp(amount, 0., 1.), tau = longest * a * a;
    return tau > 0 ? 1 - std::exp(-dt / tau) : 1;
  }
  BrushPenInput settings_{};
  bool started_{};
  Sample last_{};
  std::deque<Sample> window_;
};

}  // namespace vecto::core
