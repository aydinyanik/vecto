#include "vecto_runtime/sampling.hpp"

#include <cmath>

namespace vecto_runtime {

namespace {

// One coordinate of the cubic with end points 0 and 1 and inner control values p1, p2.
double cubic(double p1, double p2, double t) noexcept {
  const double s = 1.0 - t;
  return 3.0 * s * s * t * p1 + 3.0 * s * t * t * p2 + t * t * t;
}

double cubic_slope(double p1, double p2, double t) noexcept {
  const double s = 1.0 - t;
  return 3.0 * s * s * p1 + 6.0 * s * t * (p2 - p1) + 3.0 * t * t * (1.0 - p2);
}

}  // namespace

double bezier_progress(double x1, double y1, double x2, double y2, double u) noexcept {
  if (u <= 0.0) {
    return 0.0;
  }
  if (u >= 1.0) {
    return 1.0;
  }
  // x(t) is monotone because x1 and x2 lie in [0, 1]. Newton steps kept inside a
  // shrinking bisection bracket; the iteration count is fixed for determinism.
  double low = 0.0;
  double high = 1.0;
  double t = u;
  for (int iteration = 0; iteration < 64; ++iteration) {
    const double error = cubic(x1, x2, t) - u;
    if (error == 0.0) {
      break;
    }
    if (error > 0.0) {
      high = t;
    } else {
      low = t;
    }
    const double slope = cubic_slope(x1, x2, t);
    double next = slope > 0.0 ? t - error / slope : 0.5 * (low + high);
    if (!(next > low && next < high)) {
      next = 0.5 * (low + high);
    }
    if (next == t || high - low < 1e-15) {
      break;
    }
    t = next;
  }
  return cubic(y1, y2, t);
}

double interpolate(const KeyRecord& a, const KeyRecord& b, double frame) noexcept {
  const double start = a.value;
  const double end = b.value;
  switch (static_cast<Interpolation>(a.interpolation)) {
    case Interpolation::step:
      return frame >= static_cast<double>(b.frame) ? end : start;
    case Interpolation::linear:
    case Interpolation::bezier:
      break;
  }
  const double span = static_cast<double>(b.frame) - static_cast<double>(a.frame);
  double u = span > 0.0 ? (frame - static_cast<double>(a.frame)) / span : 1.0;
  if (u < 0.0) {
    u = 0.0;
  } else if (u > 1.0) {
    u = 1.0;
  }
  if (static_cast<Interpolation>(a.interpolation) == Interpolation::bezier) {
    u = bezier_progress(a.curve_x1, a.curve_y1, a.curve_x2, a.curve_y2, u);
  }
  return start + (end - start) * u;
}

double sample_track(const Character& character, const TrackRecord& track, double frame) noexcept {
  const std::uint32_t first = track.first_key;
  const std::uint32_t last = first + track.key_count - 1;
  const KeyRecord first_key = character.key(first);
  if (frame <= static_cast<double>(first_key.frame) || track.key_count == 1) {
    return first_key.value;
  }
  const KeyRecord last_key = character.key(last);
  if (frame >= static_cast<double>(last_key.frame)) {
    return last_key.value;
  }
  // Last key whose frame is <= frame; keys are strictly increasing.
  std::uint32_t low = first;
  std::uint32_t high = last;
  while (high - low > 1) {
    const std::uint32_t middle = low + (high - low) / 2;
    if (static_cast<double>(character.key(middle).frame) <= frame) {
      low = middle;
    } else {
      high = middle;
    }
  }
  return interpolate(character.key(low), character.key(low + 1), frame);
}

double action_frame(const ActionRecord& action, double position) noexcept {
  const double duration = action.duration;
  if (!(duration > 0.0) || !std::isfinite(position)) {
    return 0.0;
  }
  if (action.loop != 0) {
    double frame = std::fmod(position, duration);
    if (frame < 0.0) {
      frame += duration;
    }
    return frame;
  }
  if (position < 0.0) {
    return 0.0;
  }
  return position > duration ? duration : position;
}

}  // namespace vecto_runtime
