#include "wave_profile.hpp"

#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

namespace vecto::core {
namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;
// Skew keeps the peak (and Square's high fraction) at least 2% of a cycle from
// either end, so neither half of a cycle collapses to nothing.
constexpr double kSkewReach = 0.48;
// In continuous maps a jump becomes a ramp spanning at least 1% of a cycle.
constexpr double kMinimumRampHalfWidth = 0.005;
// Evaluations this close to a breakpoint use it exactly, so one-sided limits
// do not depend on roundoff in the caller's angle.
constexpr double kBreakSnap = 1.0e-9;
// Radial and Angular displacement fades in over this fraction of the cage
// radius, so the undefined direction at the center never tears the map.
constexpr double kCenterFalloff = 0.1;
// At full Fullness a Scallop arc is a circular arc meeting the source at this
// angle. A true semicircle (90°) would meet it vertically, with an infinite slope.
constexpr double kFullArcAngle = 84.0 * std::numbers::pi / 180.0;
// Cycle counts beyond this cannot keep a fractional position in a double.
constexpr double kLargestCycle = 4.0e15;

double wrap_cycle(double value) noexcept {
  value -= std::floor(value);
  return value >= 1.0 ? 0.0 : value;
}

// Signed distance from `from` to `to` around the unit cycle, in [-0.5, 0.5).
double cycle_offset(double from, double to) noexcept {
  return wrap_cycle(to - from + 0.5) - 0.5;
}

// A circular arc over x in [0, 1], 0 at both ends and 1 in the middle, meeting
// the baseline at kFullArcAngle. Returns the value and its slope.
std::pair<double, double> circular_arc(double x) noexcept {
  const double radius = 0.5 / std::sin(kFullArcAngle);
  const double below = radius * std::cos(kFullArcAngle);  // Center depth under the baseline.
  const double height = radius - below;
  const double offset = x - 0.5;
  const double root = std::sqrt(std::max(radius * radius - offset * offset, 0.0));
  return {(root - below) / height, root > 0.0 ? -offset / root / height : 0.0};
}

// Splits an unwrapped trough-aligned position into a whole cycle and an offset in [0, 1).
std::pair<std::int64_t, double> split_cycle(double position) noexcept {
  double whole = std::floor(position);
  double offset = position - whole;
  if (offset >= 1.0) {
    offset = 0.0;
    whole += 1.0;
  }
  return {static_cast<std::int64_t>(whole), offset};
}

}  // namespace

// Profiles are written in trough-aligned coordinates v = cycle + 1/4, where the
// unskewed trough sits at v = 0 and the peak at v = 1/2. In those coordinates
// sin(2π cycle) is -cos(2π v), so Phase keeps its meaning for every waveform.
WaveProfile::WaveProfile(const WaveShapeIntent& shape, bool continuous) noexcept
    : waveform_(shape.waveform), bias_(shape.bias),
      fullness_(std::isfinite(shape.fullness) ? std::clamp(shape.fullness / 100.0, 0.0, 1.0) : 0.0),
      // Sawtooth reaches its trough just after its drop, every other profile at v = 0.
      trough_(shape.waveform == WaveWaveform::sawtooth ? 0.75 : 0.0) {
  const double skew = std::isfinite(shape.skew) ? std::clamp(shape.skew / 100.0, -1.0, 1.0) : 0.0;
  peak_ = 0.5 + kSkewReach * skew;
  duty_ = 0.5 + kSkewReach * skew;
  ease_ = 4.0 * skew;
  switch (waveform_) {
    case WaveWaveform::triangle:
      breaks_[0].at = 0.0;
      breaks_[1].at = peak_;
      count_ = 2;
      break;
    case WaveWaveform::scallop:
      breaks_[0].at = 0.0;
      count_ = 1;
      break;
    case WaveWaveform::square:
      breaks_[0].at = 0.5 - duty_ * 0.5;
      breaks_[1].at = 0.5 + duty_ * 0.5;
      count_ = 2;
      break;
    case WaveWaveform::sawtooth:
      breaks_[0].at = 0.75;
      count_ = 1;
      break;
    case WaveWaveform::sine:
    case WaveWaveform::loop:
      count_ = 0;
      break;
  }
  const bool jumps = waveform_ == WaveWaveform::square || waveform_ == WaveWaveform::sawtooth;
  const double roundness = std::isfinite(shape.roundness)
      ? std::clamp(shape.roundness / 100.0, 0.0, 1.0) : 0.0;
  for (std::size_t index = 0; index < count_; ++index) {
    auto& entry = breaks_[index];
    double gap = 1.0;
    if (count_ == 2) {
      const double other = breaks_[1 - index].at;
      gap = std::min(wrap_cycle(other - entry.at), wrap_cycle(entry.at - other));
    }
    // Neighbouring rounding windows may touch but never overlap.
    const double limit = gap * 0.5;
    entry.half_width = roundness * limit;
    if (jumps && continuous)
      entry.half_width = std::max(entry.half_width, std::min(kMinimumRampHalfWidth, limit));
    cycle_breaks_[index] = wrap_cycle(entry.at - 0.25);
  }
  steps_ = jumps && breaks_[0].half_width == 0.0;
}

WaveValue WaveProfile::raw(double v, int side) const noexcept {
  // A left-sided limit treats a breakpoint as the end of the piece before it.
  const auto before = [side](double value, double limit) {
    return side < 0 ? value <= limit : value < limit;
  };
  WaveValue value;
  // Skew warp: the trough stays at v = 0 and the peak moves to v = peak_.
  const bool rising = before(v, peak_);
  const double warped = rising ? 0.5 * v / peak_ : 0.5 + 0.5 * (v - peak_) / (1.0 - peak_);
  const double warp_slope = rising ? 0.5 / peak_ : 0.5 / (1.0 - peak_);
  switch (waveform_) {
    case WaveWaveform::sine:
    case WaveWaveform::loop: {
      const double angle = kTwoPi * warped;
      value.normal = -std::cos(angle);
      value.normal_slope = kTwoPi * std::sin(angle) * warp_slope;
      if (waveform_ == WaveWaveform::loop) {
        // The pen also travels along the source, a quarter cycle ahead, so the
        // path turns back on itself near each peak once Amplitude is large enough.
        value.tangent = std::sin(angle);
        value.tangent_slope = kTwoPi * std::cos(angle) * warp_slope;
      }
      break;
    }
    case WaveWaveform::triangle:
      value.normal = rising ? -1.0 + 4.0 * warped : 3.0 - 4.0 * warped;
      value.normal_slope = (rising ? 4.0 : -4.0) * warp_slope;
      break;
    case WaveWaveform::scallop: {
      // Arcs between cusps at the troughs: half a sine, filled out toward a
      // circular arc by Fullness.
      double arc = std::sin(std::numbers::pi * warped);
      double arc_slope = std::numbers::pi * std::cos(std::numbers::pi * warped);
      if (fullness_ > 0.0) {
        const auto [circle, circle_slope] = circular_arc(warped);
        arc = std::lerp(arc, circle, fullness_);
        arc_slope = std::lerp(arc_slope, circle_slope, fullness_);
      }
      value.normal = 2.0 * arc - 1.0;
      value.normal_slope = 2.0 * arc_slope * warp_slope;
      break;
    }
    case WaveWaveform::square: {
      const bool high = !before(v, breaks_[0].at) && before(v, breaks_[1].at);
      value.normal = high ? 1.0 : -1.0;
      break;
    }
    case WaveWaveform::sawtooth: {
      // Rises through zero at cycle 0 and drops at cycle 1/2. Skew eases the ramp.
      const double ramp = before(v, 0.75) ? v + 0.25 : v - 0.75;
      if (std::abs(ease_) < 1.0e-6) {
        value.normal = 2.0 * ramp - 1.0;
        value.normal_slope = 2.0;
      } else {
        const double scale = 1.0 / std::expm1(ease_);
        value.normal = 2.0 * std::expm1(ease_ * ramp) * scale - 1.0;
        value.normal_slope = 2.0 * ease_ * std::exp(ease_ * ramp) * scale;
      }
      break;
    }
  }
  return value;
}

// One piece of the profile at whole cycle `cycle` and offset `v`, with Bias applied.
WaveValue WaveProfile::piece(std::int64_t cycle, double v, int side) const noexcept {
  // A left-sided limit at a cycle start is the end of the previous cycle.
  if (side < 0 && v == 0.0) {
    --cycle;
    v = 1.0;
  }
  WaveValue value = raw(v, side);
  if (bias_ == WaveBias::centered) return value;
  value.normal = (value.normal + (bias_ == WaveBias::inward ? -1.0 : 1.0)) * 0.5;
  value.normal_slope *= 0.5;
  if (bias_ == WaveBias::alternating) {
    // Each cycle runs from trough to trough, where the one-sided profile is
    // zero, so switching sides there keeps the path connected.
    const bool before_trough = v < trough_ || (v == trough_ && side < 0);
    const std::int64_t index = before_trough ? cycle - 1 : cycle;
    if ((index & 1) != 0) {
      value.normal = -value.normal;
      value.normal_slope = -value.normal_slope;
    }
  }
  return value;
}

WaveValue WaveProfile::at(double cycle, int side) const noexcept {
  if (!std::isfinite(cycle) || std::abs(cycle) > kLargestCycle) return {};
  auto [whole, v] = split_cycle(cycle + 0.25);
  for (std::size_t index = 0; index < count_; ++index) {
    const double at = breaks_[index].at;
    if (std::abs(cycle_offset(at, v)) >= kBreakSnap) continue;
    // Snapping across a cycle start moves to the neighbouring cycle.
    if (v - at > 0.5) ++whole;
    if (at - v > 0.5) --whole;
    v = at;
  }
  for (std::size_t index = 0; index < count_; ++index) {
    const auto& entry = breaks_[index];
    const double offset = cycle_offset(entry.at, v);
    if (entry.half_width <= 0.0 || std::abs(offset) >= entry.half_width) continue;
    // Replace the corner or jump with a cubic Hermite bridge that matches the
    // profile's value and slope at both window ends (C1 continuous). Bias is
    // already applied at the ends, so an Alternating side switch is bridged too.
    const double center = static_cast<double>(whole) + v - offset;
    const double span = 2.0 * entry.half_width;
    const auto [start_cycle, start_v] = split_cycle(center - entry.half_width);
    const auto [end_cycle, end_v] = split_cycle(center + entry.half_width);
    const auto start = piece(start_cycle, start_v, 1);
    const auto end = piece(end_cycle, end_v, -1);
    const double t = (offset + entry.half_width) / span;
    const double t2 = t * t, t3 = t2 * t;
    const double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t;
    const double h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
    const double d00 = 6 * t2 - 6 * t, d10 = 3 * t2 - 4 * t + 1;
    const double d01 = -6 * t2 + 6 * t, d11 = 3 * t2 - 2 * t;
    WaveValue value;
    value.normal = h00 * start.normal + h10 * span * start.normal_slope +
                   h01 * end.normal + h11 * span * end.normal_slope;
    value.normal_slope = (d00 * start.normal + d10 * span * start.normal_slope +
                          d01 * end.normal + d11 * span * end.normal_slope) / span;
    return value;
  }
  return piece(whole, v, side);
}

double whole_wave_cycles(double frequency, bool alternating) noexcept {
  if (!(frequency > 0.0)) return 0.0;
  // Alternating needs an even count, or two cycles on the same side meet.
  if (alternating) return std::max(2.0, 2.0 * std::round(frequency * 0.5));
  return std::max(1.0, std::round(frequency));
}

Point wave_point(Point point, const BendIntent& bend, Rect scope_bounds) noexcept {
  const WaveProfile profile(bend.wave, true);
  const double phase = bend.phase / 360.0;
  if (bend.space_mode == DeformerSpaceMode::field_2d) {
    const bool horizontal = bend.axis == BendAxis::horizontal;
    const double axis_min = horizontal ? scope_bounds.x : scope_bounds.y;
    const double axis_extent = horizontal ? scope_bounds.width : scope_bounds.height;
    const double axis = horizontal ? point.x : point.y;
    const double perpendicular = horizontal ? point.y : point.x;
    const double normalized = axis_extent != 0.0 ? (axis - axis_min) / axis_extent : 0.0;
    const auto value = profile.at(bend.frequency * normalized + phase);
    const double moved_axis = axis + bend.amplitude * value.tangent;
    const double moved_perpendicular = perpendicular + bend.amplitude * value.normal;
    return horizontal ? Point{moved_axis, moved_perpendicular}
                      : Point{moved_perpendicular, moved_axis};
  }
  const Point center{scope_bounds.x + scope_bounds.width * 0.5,
                     scope_bounds.y + scope_bounds.height * 0.5};
  const double dx = point.x - center.x;
  const double dy = point.y - center.y;
  const double radius = std::hypot(dx, dy);
  if (!(radius > 1.0e-12)) return point;
  const double reach = std::max(std::hypot(scope_bounds.width, scope_bounds.height) * 0.5, 1.0e-12);
  const double cycle = bend.space_mode == DeformerSpaceMode::angular
      ? whole_wave_cycles(bend.frequency, bend.wave.bias == WaveBias::alternating) *
            std::atan2(dy, dx) / kTwoPi + phase
      : bend.frequency * radius / reach + phase;
  const auto value = profile.at(cycle);
  const double fade = std::clamp(radius / (kCenterFalloff * reach), 0.0, 1.0);
  const double scale = bend.amplitude * fade * fade * (3.0 - 2.0 * fade);
  const Point outward{dx / radius, dy / radius};
  const Point around{-outward.y, outward.x};
  return {point.x + scale * (value.normal * outward.x + value.tangent * around.x),
          point.y + scale * (value.normal * outward.y + value.tangent * around.y)};
}

}  // namespace vecto::core
