#include "graph_cut_segmentation.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <numbers>

namespace vecto::application::detail {
namespace {
using Color = std::array<double, 3>;

// Five full-covariance Gaussians per class, as in GrabCut.
class ColorModel final {
 public:
  void fit(const std::vector<Color>& samples) {
    count_ = 0;
    if (samples.empty()) return;
    constexpr int k = 5;
    // Deterministic seeds: luminance quantiles, then Lloyd iterations.
    std::vector<std::size_t> order(samples.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    const auto luma = [&](std::size_t i) { return samples[i][0] * .299 + samples[i][1] * .587 + samples[i][2] * .114; };
    std::ranges::sort(order, {}, luma);
    std::array<Color, k> centers{};
    for (int c = 0; c < k; ++c) centers[std::size_t(c)] = samples[order[(order.size() - 1) * std::size_t(2 * c + 1) / (2 * k)]];
    std::vector<int> label(samples.size());
    for (int iteration = 0; iteration < 10; ++iteration) {
      std::array<Color, k> sum{}; std::array<double, k> n{};
      for (std::size_t i = 0; i < samples.size(); ++i) {
        int best = 0; double nearest = std::numeric_limits<double>::max();
        for (int c = 0; c < k; ++c) {
          double d = 0;
          for (int e = 0; e < 3; ++e) d += (samples[i][std::size_t(e)] - centers[std::size_t(c)][std::size_t(e)]) *
              (samples[i][std::size_t(e)] - centers[std::size_t(c)][std::size_t(e)]);
          if (d < nearest) { nearest = d; best = c; }
        }
        label[i] = best; n[std::size_t(best)] += 1;
        for (int e = 0; e < 3; ++e) sum[std::size_t(best)][std::size_t(e)] += samples[i][std::size_t(e)];
      }
      for (int c = 0; c < k; ++c)
        if (n[std::size_t(c)] > 0) for (int e = 0; e < 3; ++e) centers[std::size_t(c)][std::size_t(e)] = sum[std::size_t(c)][std::size_t(e)] / n[std::size_t(c)];
    }
    std::array<std::array<double, 9>, k> second{}; std::array<double, k> n{}; std::array<Color, k> mean{};
    for (std::size_t i = 0; i < samples.size(); ++i) {
      const auto c = std::size_t(label[i]); n[c] += 1;
      for (int a = 0; a < 3; ++a) {
        mean[c][std::size_t(a)] += samples[i][std::size_t(a)];
        for (int b = 0; b < 3; ++b) second[c][std::size_t(a * 3 + b)] += samples[i][std::size_t(a)] * samples[i][std::size_t(b)];
      }
    }
    for (int c = 0; c < k; ++c) {
      const auto ci = std::size_t(c);
      if (n[ci] < 1) continue;
      auto& g = gaussians_[std::size_t(count_)];
      for (int a = 0; a < 3; ++a) g.mean[std::size_t(a)] = mean[ci][std::size_t(a)] / n[ci];
      std::array<double, 9> cov{};
      for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b)
        cov[std::size_t(a * 3 + b)] = second[ci][std::size_t(a * 3 + b)] / n[ci] - g.mean[std::size_t(a)] * g.mean[std::size_t(b)];
      // Keeps flat clusters invertible and lets few seed pixels match their neighbors' shades.
      for (int a = 0; a < 3; ++a) cov[std::size_t(a * 4)] += 1.0;
      const double det = cov[0] * (cov[4] * cov[8] - cov[5] * cov[7]) - cov[1] * (cov[3] * cov[8] - cov[5] * cov[6]) +
          cov[2] * (cov[3] * cov[7] - cov[4] * cov[6]);
      if (!(det > 0)) continue;
      g.inverse = {(cov[4] * cov[8] - cov[5] * cov[7]) / det, (cov[2] * cov[7] - cov[1] * cov[8]) / det,
          (cov[1] * cov[5] - cov[2] * cov[4]) / det, (cov[5] * cov[6] - cov[3] * cov[8]) / det,
          (cov[0] * cov[8] - cov[2] * cov[6]) / det, (cov[2] * cov[3] - cov[0] * cov[5]) / det,
          (cov[3] * cov[7] - cov[4] * cov[6]) / det, (cov[1] * cov[6] - cov[0] * cov[7]) / det,
          (cov[0] * cov[4] - cov[1] * cov[3]) / det};
      g.offset = std::log(n[ci] / double(samples.size())) - 0.5 * std::log(det) - 1.5 * std::log(2 * std::numbers::pi);
      ++count_;
    }
  }
  // Negative log-likelihood, combined over components with log-sum-exp.
  [[nodiscard]] double cost(const Color& x) const {
    if (!count_) return 0;
    std::array<double, 5> terms{}; double top = -std::numeric_limits<double>::max();
    for (int c = 0; c < count_; ++c) {
      const auto& g = gaussians_[std::size_t(c)];
      const double d0 = x[0] - g.mean[0], d1 = x[1] - g.mean[1], d2 = x[2] - g.mean[2];
      const auto& m = g.inverse;
      const double q = d0 * (m[0] * d0 + m[1] * d1 + m[2] * d2) + d1 * (m[3] * d0 + m[4] * d1 + m[5] * d2) +
          d2 * (m[6] * d0 + m[7] * d1 + m[8] * d2);
      terms[std::size_t(c)] = g.offset - 0.5 * q; top = std::max(top, terms[std::size_t(c)]);
    }
    double sum = 0;
    for (int c = 0; c < count_; ++c) sum += std::exp(terms[std::size_t(c)] - top);
    return -(top + std::log(sum));
  }
 private:
  struct Gaussian { Color mean{}; std::array<double, 9> inverse{}; double offset{}; };
  std::array<Gaussian, 5> gaussians_{};
  int count_{};
};

// Boykov-Kolmogorov max-flow on an 8-connected grid. Arc `node * 8 + k` leaves
// `node` toward direction k; its sister is the opposite direction (k + 4) & 7 at
// the neighbor. Parents are arcs from a node toward its parent.
class GridFlow final {
 public:
  static constexpr std::array<int, 8> dx{1, 1, 0, -1, -1, -1, 0, 1}, dy{0, 1, 1, 1, 0, -1, -1, -1};
  GridFlow(int width, int height)
      : width_(width), height_(height), cap_(std::size_t(width) * height * 8), terminal_(std::size_t(width) * height),
        parent_(std::size_t(width) * height, free_), stamp_(std::size_t(width) * height), dist_(std::size_t(width) * height),
        sink_(std::size_t(width) * height), active_(std::size_t(width) * height) {}
  int head(int arc) const {
    const int node = arc >> 3, k = arc & 7, x = node % width_ + dx[std::size_t(k)], y = node / width_ + dy[std::size_t(k)];
    return x < 0 || y < 0 || x >= width_ || y >= height_ ? -1 : y * width_ + x;
  }
  int sister(int arc) const { return head(arc) * 8 + ((arc + 4) & 7); }
  // Symmetric n-link between a node and its neighbor in direction k < 4.
  void link(int node, int k, float weight) {
    const int arc = node * 8 + k;
    if (head(arc) < 0) return;
    cap_[std::size_t(arc)] = weight; cap_[std::size_t(sister(arc))] = weight;
  }
  // Capacities from the source (foreground) and to the sink (background).
  void terminal(int node, float source, float sink) { terminal_[std::size_t(node)] = source - sink; }
  void solve() {
    const int count = width_ * height_;
    for (int i = 0; i < count; ++i) {
      if (terminal_[std::size_t(i)] == 0) continue;
      sink_[std::size_t(i)] = terminal_[std::size_t(i)] < 0; parent_[std::size_t(i)] = terminal_parent_;
      dist_[std::size_t(i)] = 1; activate(i);
    }
    for (;;) {
      const int i = next_active();
      if (i < 0) break;
      int middle = -1;
      for (int k = 0; k < 8 && middle < 0; ++k) {
        const int arc = i * 8 + k, j = head(arc);
        if (j < 0) continue;
        const bool open = sink_[std::size_t(i)] ? cap_[std::size_t(sister(arc))] > 0 : cap_[std::size_t(arc)] > 0;
        if (!open) continue;
        if (parent_[std::size_t(j)] == free_) {
          sink_[std::size_t(j)] = sink_[std::size_t(i)]; parent_[std::size_t(j)] = sister(arc);
          stamp_[std::size_t(j)] = stamp_[std::size_t(i)]; dist_[std::size_t(j)] = dist_[std::size_t(i)] + 1; activate(j);
        } else if (sink_[std::size_t(j)] != sink_[std::size_t(i)]) {
          middle = sink_[std::size_t(i)] ? sister(arc) : arc;
        } else if (stamp_[std::size_t(j)] <= stamp_[std::size_t(i)] && dist_[std::size_t(j)] > dist_[std::size_t(i)]) {
          parent_[std::size_t(j)] = sister(arc); stamp_[std::size_t(j)] = stamp_[std::size_t(i)];
          dist_[std::size_t(j)] = dist_[std::size_t(i)] + 1;
        }
      }
      ++time_;
      if (middle < 0) continue;
      augment(middle);
      while (!orphans_.empty()) {
        const int orphan = orphans_.front(); orphans_.pop_front();
        adopt(orphan);
      }
      if (parent_[std::size_t(i)] != free_) { active_[std::size_t(i)] = 1; queue_.push_front(i); }
    }
  }
  // Nodes in the source tree are foreground; free nodes default to background.
  [[nodiscard]] bool foreground(int node) const { return parent_[std::size_t(node)] != free_ && !sink_[std::size_t(node)]; }
 private:
  static constexpr int free_ = -1, terminal_parent_ = -2, orphan_ = -3;
  void activate(int node) {
    if (active_[std::size_t(node)]) return;
    active_[std::size_t(node)] = 1; queue_.push_back(node);
  }
  int next_active() {
    while (!queue_.empty()) {
      const int node = queue_.front(); queue_.pop_front(); active_[std::size_t(node)] = 0;
      if (parent_[std::size_t(node)] != free_) return node;
    }
    return -1;
  }
  void augment(int middle) {
    float bottleneck = cap_[std::size_t(middle)];
    int i = middle >> 3;
    for (int a; (a = parent_[std::size_t(i)]) != terminal_parent_; i = head(a)) bottleneck = std::min(bottleneck, cap_[std::size_t(sister(a))]);
    bottleneck = std::min(bottleneck, terminal_[std::size_t(i)]);
    i = head(middle);
    for (int a; (a = parent_[std::size_t(i)]) != terminal_parent_; i = head(a)) bottleneck = std::min(bottleneck, cap_[std::size_t(a)]);
    bottleneck = std::min(bottleneck, -terminal_[std::size_t(i)]);
    cap_[std::size_t(sister(middle))] += bottleneck; cap_[std::size_t(middle)] -= bottleneck;
    i = middle >> 3;
    for (int a; (a = parent_[std::size_t(i)]) != terminal_parent_; i = head(a)) {
      cap_[std::size_t(a)] += bottleneck; cap_[std::size_t(sister(a))] -= bottleneck;
      if (cap_[std::size_t(sister(a))] <= 0) orphan(i);
    }
    terminal_[std::size_t(i)] -= bottleneck;
    if (terminal_[std::size_t(i)] <= 0) orphan(i);
    i = head(middle);
    for (int a; (a = parent_[std::size_t(i)]) != terminal_parent_; i = head(a)) {
      cap_[std::size_t(sister(a))] += bottleneck; cap_[std::size_t(a)] -= bottleneck;
      if (cap_[std::size_t(a)] <= 0) orphan(i);
    }
    terminal_[std::size_t(i)] += bottleneck;
    if (terminal_[std::size_t(i)] >= 0) orphan(i);
  }
  void orphan(int node) { parent_[std::size_t(node)] = orphan_; orphans_.push_back(node); }
  // Finds the closest valid parent in the same tree, or frees the node.
  void adopt(int i) {
    const bool sink = sink_[std::size_t(i)];
    int best = -1, best_dist = std::numeric_limits<int>::max();
    for (int k = 0; k < 8; ++k) {
      const int arc = i * 8 + k, j0 = head(arc);
      if (j0 < 0 || (sink ? cap_[std::size_t(arc)] : cap_[std::size_t(sister(arc))]) <= 0) continue;
      if (sink_[std::size_t(j0)] != std::uint8_t(sink) || parent_[std::size_t(j0)] == free_) continue;
      int d = 0, j = j0;
      for (;;) {
        if (stamp_[std::size_t(j)] == time_) { d += dist_[std::size_t(j)]; break; }
        const int a = parent_[std::size_t(j)]; ++d;
        if (a == terminal_parent_) { stamp_[std::size_t(j)] = time_; dist_[std::size_t(j)] = 1; break; }
        if (a == orphan_) { d = std::numeric_limits<int>::max(); break; }
        j = head(a);
      }
      if (d == std::numeric_limits<int>::max()) continue;
      if (d < best_dist) { best = arc; best_dist = d; }
      for (j = j0; stamp_[std::size_t(j)] != time_; j = head(parent_[std::size_t(j)])) { stamp_[std::size_t(j)] = time_; dist_[std::size_t(j)] = d--; }
    }
    if (best >= 0) {
      parent_[std::size_t(i)] = best; stamp_[std::size_t(i)] = time_; dist_[std::size_t(i)] = best_dist + 1;
      return;
    }
    parent_[std::size_t(i)] = free_;
    for (int k = 0; k < 8; ++k) {
      const int arc = i * 8 + k, j = head(arc);
      if (j < 0 || sink_[std::size_t(j)] != std::uint8_t(sink)) continue;
      const int a = parent_[std::size_t(j)];
      if (a == free_) continue;
      if ((sink ? cap_[std::size_t(arc)] : cap_[std::size_t(sister(arc))]) > 0) activate(j);
      if (a != terminal_parent_ && a != orphan_ && head(a) == i) orphan(j);
    }
  }
  int width_, height_;
  std::vector<float> cap_, terminal_;
  std::vector<int> parent_, stamp_, dist_;
  std::vector<std::uint8_t> sink_, active_;
  std::deque<int> queue_, orphans_;
  int time_{1};
};
} // namespace

std::vector<std::uint8_t> graph_cut_segment(int width, int height, std::span<const std::uint8_t> rgb,
    std::span<const std::uint8_t> keep, std::span<const std::uint8_t> remove, int iterations,
    std::span<const std::uint8_t> probable) {
  const auto count = std::size_t(width) * std::size_t(height);
  std::vector<std::uint8_t> label(count);
  if (width < 2 || height < 2 || rgb.size() != count * 3 || keep.size() != count || remove.size() != count) return label;
  if (!probable.empty() && probable.size() != count) return label;
  const auto color = [&](std::size_t i) { return Color{double(rgb[i * 3]), double(rgb[i * 3 + 1]), double(rgb[i * 3 + 2])}; };
  for (std::size_t i = 0; i < count; ++i) {
    const bool seeded = keep[i] >= 128 || (!probable.empty() && probable[i] >= 128);
    label[i] = seeded && remove[i] < 128;
  }
  if (std::ranges::none_of(label, [](auto v) { return v != 0; })) return label;
  // Contrast term: beta normalizes the mean squared neighbor difference.
  double total = 0; std::size_t pairs = 0;
  for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) for (int k = 0; k < 4; ++k) {
    const int nx = x + GridFlow::dx[std::size_t(k)], ny = y + GridFlow::dy[std::size_t(k)];
    if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
    const auto a = color(std::size_t(y) * width + x), b = color(std::size_t(ny) * width + nx);
    total += (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]); ++pairs;
  }
  const double beta = total > 0 ? double(pairs) / (2 * total) : 0, gamma = 50, hard = 1e6;
  const std::size_t stride = std::max<std::size_t>(1, count / 40000);
  for (int iteration = 0; iteration < std::max(1, iterations); ++iteration) {
    // Initially everything outside Keep is probably background, as in GrabCut's mask mode.
    std::vector<Color> fg, bg;
    for (std::size_t i = 0; i < count; i += stride) (label[i] ? fg : bg).push_back(color(i));
    if (fg.empty() || bg.empty()) break;
    ColorModel foreground, background; foreground.fit(fg); background.fit(bg);
    GridFlow flow(width, height);
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
      const int node = y * width + x; const auto i = std::size_t(node); const auto c = color(i);
      if (remove[i] >= 128) flow.terminal(node, 0, float(hard));
      else if (keep[i] >= 128) flow.terminal(node, float(hard), 0);
      else flow.terminal(node, float(background.cost(c)), float(foreground.cost(c)));
      for (int k = 0; k < 4; ++k) {
        const int nx = x + GridFlow::dx[std::size_t(k)], ny = y + GridFlow::dy[std::size_t(k)];
        if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
        const auto d = color(std::size_t(ny) * width + nx);
        const double diff = (c[0] - d[0]) * (c[0] - d[0]) + (c[1] - d[1]) * (c[1] - d[1]) + (c[2] - d[2]) * (c[2] - d[2]);
        flow.link(node, k, float(gamma / ((k & 1) ? std::numbers::sqrt2 : 1.0) * std::exp(-beta * diff)));
      }
    }
    flow.solve();
    for (std::size_t i = 0; i < count; ++i) label[i] = flow.foreground(int(i));
  }
  return label;
}

std::vector<std::uint8_t> distinct_from_background(int width, int height, std::span<const std::uint8_t> rgb,
                                                   std::span<const std::uint8_t> background) {
  const auto count = std::size_t(std::max(width, 0)) * std::size_t(std::max(height, 0));
  std::vector<std::uint8_t> distinct(count);
  if (!count || rgb.size() != count * 3 || background.size() != count) return distinct;
  using Sample = std::array<float, 3>;
  const auto sample = [&](std::size_t i) { return Sample{float(rgb[i * 3]), float(rgb[i * 3 + 1]), float(rgb[i * 3 + 2])}; };
  const auto distance = [](const Sample& a, const Sample& b) {
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
  };
  std::vector<Sample> samples;
  for (std::size_t i = 0; i < count; ++i)
    if (background[i] >= 128) samples.push_back(sample(i));
  if (samples.empty()) return distinct;
  // Eight representative background colors by k-means.
  std::vector<Sample> centers;
  for (std::size_t k = 0; k < 8; ++k) centers.push_back(samples[k * samples.size() / 8]);
  for (int iteration = 0; iteration < 6; ++iteration) {
    std::vector<std::array<float, 4>> sums(centers.size());
    for (const auto& s : samples) {
      std::size_t nearest = 0;
      for (std::size_t k = 1; k < centers.size(); ++k)
        if (distance(s, centers[k]) < distance(s, centers[nearest])) nearest = k;
      for (std::size_t c = 0; c < 3; ++c) sums[nearest][c] += s[c];
      sums[nearest][3] += 1;
    }
    for (std::size_t k = 0; k < centers.size(); ++k)
      if (sums[k][3] > 0) centers[k] = {sums[k][0] / sums[k][3], sums[k][1] / sums[k][3], sums[k][2] / sums[k][3]};
  }
  constexpr float kDistinct = 48.f * 48.f;
  for (std::size_t i = 0; i < count; ++i) {
    if (background[i] >= 128) continue;
    const auto color = sample(i);
    float best = std::numeric_limits<float>::max();
    for (const auto& center : centers) best = std::min(best, distance(color, center));
    if (best > kDistinct) distinct[i] = 255;
  }
  return distinct;
}
} // namespace vecto::application::detail
