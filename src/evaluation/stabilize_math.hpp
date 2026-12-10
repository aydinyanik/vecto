#pragma once
// Math shared by Stabilize and perspective stabilization (docs/features/motion-tracking.md 7).
//
// The Smooth path: per channel, the least-squares line through the raw values of the 2·radius + 1 frames centred
// on a frame, the window slid inside the valid run near its ends (the whole run when it is shorter),
// evaluated at that frame. A local linear fit keeps linear pans exact everywhere and keeps smoothing
// up to the run's ends with the same window length; O(1) from the run's prefix sums (Σ raw, Σ i·raw,
// i = offset - run begin, over the run's earlier frames).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "vecto/core/document_value_types.hpp"

namespace vecto::core::detail {
template <std::size_t N>
struct SmoothFrame final {
  std::array<double, N> raw{}, sum{}, moment{};
  std::int32_t run_begin{}, run_end{};  // the valid run [begin, end) of offsets holding this frame
  bool valid{};
};

// Fills the runs and prefix sums of `frames` (offsets first, first + 1, ...).
template <std::size_t N>
void smooth_runs(std::span<SmoothFrame<N>> frames, std::int32_t first) {
  for (std::size_t j = 0; j < frames.size();) {
    if (!frames[j].valid) { ++j; continue; }
    std::size_t end = j;
    while (end < frames.size() && frames[end].valid) ++end;
    std::array<double, N> sum{}, moment{};
    for (std::size_t k = j; k < end; ++k) {
      auto& frame = frames[k];
      frame.run_begin = first + std::int32_t(j);
      frame.run_end = first + std::int32_t(end);
      frame.sum = sum;
      frame.moment = moment;
      const double i = double(k - j);
      for (std::size_t q = 0; q < N; ++q) { sum[q] += frame.raw[q]; moment[q] += i * frame.raw[q]; }
    }
    j = end;
  }
}

// The fit at `offset`; `frame_at(offset)` returns a frame with raw / sum / moment / run_begin / run_end.
template <std::size_t N, class FrameAt>
std::array<double, N> smooth_fit(const FrameAt& frame_at, std::int32_t offset, std::int64_t radius) {
  const auto& frame = frame_at(offset);
  const std::int64_t begin = frame.run_begin, end = frame.run_end;
  const std::int64_t n = std::min<std::int64_t>(2 * radius + 1, end - begin);
  std::array<double, N> result{};
  for (std::size_t q = 0; q < N; ++q) result[q] = frame.raw[q];
  if (n <= 1) return result;
  const std::int64_t low = std::clamp<std::int64_t>(offset - radius, begin, end - n), high = low + n - 1;
  const auto& lo = frame_at(std::int32_t(low));
  const auto& hi = frame_at(std::int32_t(high));
  const double count = double(n), i_low = double(low - begin), i_high = double(high - begin);
  const double i_mean = (i_low + i_high) / 2, i_now = double(offset - begin);
  const double sxx = count * (count * count - 1) / 12;  // Σ (i - ī)² over n consecutive indices
  for (std::size_t q = 0; q < N; ++q) {
    const double s0 = hi.sum[q] + hi.raw[q] - lo.sum[q];
    const double s1 = hi.moment[q] + i_high * hi.raw[q] - lo.moment[q];
    const double slope = (s1 - i_mean * s0) / sxx;
    result[q] = s0 / count + slope * (i_now - i_mean);
  }
  return result;
}

// Auto Scale: the smallest zoom about `centre` with which the corrected plate `quad` (convex, the
// plate's corners after the correction) covers the plate rectangle `rect` (corrected quadrilateral
// containment); nothing when the centre leaves the corrected plate.
inline std::optional<double> cover_scale(const std::array<Point, 4>& quad, const std::array<Point, 4>& rect, Point centre) noexcept {
  Point mid{};
  for (const auto& p : quad) { mid.x += p.x / 4; mid.y += p.y / 4; }
  double z = 1;
  for (std::size_t j = 0; j < 4; ++j) {
    const auto& v = quad[j];
    const auto& w = quad[(j + 1) % 4];
    Point n{-(w.y - v.y), w.x - v.x};
    if (n.x * (mid.x - v.x) + n.y * (mid.y - v.y) < 0) n = {-n.x, -n.y};
    const double alpha = n.x * (centre.x - v.x) + n.y * (centre.y - v.y);
    for (const auto& corner : rect) {
      const double beta = n.x * (corner.x - centre.x) + n.y * (corner.y - centre.y);
      if (beta >= 0) continue;
      if (!(alpha > 1e-9)) return std::nullopt;
      z = std::max(z, -beta / alpha);
    }
  }
  return z;
}
}  // namespace vecto::core::detail
