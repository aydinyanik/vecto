#pragma once
// Temporal track sampling (docs/features/motion-tracking.md 12.3). Motion Blur integrates the
// published motion of what Track and Stabilize constraints and Track Sample links move; its probes
// evaluate times inside the shutter interval around a frame (the shutter centre). There, tracks
// sample between the accepted samples of adjacent decoded frames of one valid interval: a cubic
// (Catmull-Rom) path through the neighbouring samples, offset so that the centre equals the
// frame-identity sample. Taps never interpolate across lost or excluded frames, the end of a
// tracked interval, a held plate (the clip's mapping does not advance), or a jump or reversal of
// the clip's time mapping between the centre and the tap: they hold the centre instead.
// No decode and no second retimer: the offsets come from the clip's own time mapping.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace vecto::core {

// Source frames a tap may reach from its centre frame; farther holds (a huge speed or a jump).
inline constexpr int kTemporalReach = 16;

// A tap's continuous source-frame offset from the centre's own position in one tracked interval.
struct TemporalOffset final {
  double delta{};  // source frames after the centre (negative: before; 0: the centre itself)
  bool hold{};     // the mapping jumps or reverses between centre and tap: the tap holds the centre
};
// From the continuous source positions (frame offset plus the fraction through that frame) the
// clip's mapping gives at the centre, halfway to the tap and at the tap: a smooth mapping moves
// half as far to the midpoint; a step, a loop wrap or a reversal does not.
[[nodiscard]] TemporalOffset temporal_offset(double centre, double middle, double tap) noexcept;

// The Catmull-Rom path through `at(i)` (consecutive frame offsets of one interval; nothing where a
// frame is lost, excluded or outside the interval) at continuous offset `u`, restricted to the
// valid run that contains `origin` (u clamps to its ends, so a tap holds there). Nothing when
// `origin` itself has no value. Ends of the run repeat their sample for the missing neighbour.
template <std::size_t N, class At>
[[nodiscard]] std::optional<std::array<double, N>> temporal_value(const At& at, std::int32_t origin, double u) {
  using Value = std::array<double, N>;
  const std::optional<Value> centre = at(origin);
  if (!centre) return std::nullopt;
  if (!std::isfinite(u)) return centre;
  u = std::clamp(u, double(origin) - kTemporalReach, double(origin) + kTemporalReach);
  // The valid run around `origin`, scanned only as far as the tap needs (plus one neighbour).
  std::int32_t lo = origin, hi = origin;
  const auto need_lo = std::int32_t(std::floor(std::min(u, double(origin)))) - 1;
  const auto need_hi = std::int32_t(std::ceil(std::max(u, double(origin)))) + 1;
  while (lo > need_lo && at(lo - 1)) --lo;
  while (hi < need_hi && at(hi + 1)) ++hi;
  // A run end clamps the tap (it holds there); a scan stopped by the tap's need lies beyond it.
  u = std::clamp(u, double(lo), double(hi));
  auto i = std::int32_t(std::floor(u));
  double t = u - i;
  if (i >= hi) { i = hi; t = 0; }
  const auto value = [&](std::int32_t k) { return *at(std::clamp(k, lo, hi)); };
  const Value p0 = value(i - 1), p1 = value(i), p2 = value(i + 1), p3 = value(i + 2);
  Value result{};
  const double t2 = t * t, t3 = t2 * t;
  for (std::size_t c = 0; c < N; ++c)
    result[c] = 0.5 * (2 * p1[c] + (p2[c] - p0[c]) * t + (2 * p0[c] - 5 * p1[c] + 4 * p2[c] - p3[c]) * t2 +
                       (3 * p1[c] - p0[c] - 3 * p2[c] + p3[c]) * t3);
  return result;
}

// The shutter tap's value of a path whose frame-identity value at the centre is `centre`: the centre
// plus the path's change from the centre's continuous position `u` to `u + offset.delta`. Exactly
// `centre` at the centre and on held taps.
template <std::size_t N, class At>
[[nodiscard]] std::array<double, N> temporal_tap(const At& at, std::int32_t origin, double u, const TemporalOffset& offset,
                                                 std::array<double, N> centre) {
  if (offset.hold || offset.delta == 0) return centre;
  const auto from = temporal_value<N>(at, origin, u);
  const auto to = temporal_value<N>(at, origin, u + offset.delta);
  if (!from || !to) return centre;
  for (std::size_t c = 0; c < N; ++c) centre[c] += (*to)[c] - (*from)[c];
  return centre;
}

}  // namespace vecto::core
