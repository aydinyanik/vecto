#include "vecto/application/color_recolor.hpp"

#include "vecto/application/color_harmony.hpp"
#include "vecto/core/color_animation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <random>

namespace vecto::application {
namespace {

constexpr double kNeutralChroma = .03;

bool neutral(const core::OklchColor& c, double alpha) { return c.chroma < kNeutralChroma || alpha <= 0; }

using Lab = std::array<double, 3>;

Lab oklab(core::Color color) {
  const auto c = core::animation_oklch(color);
  const double h = c.hue * std::numbers::pi / 180.0;
  return {c.lightness, c.chroma * std::cos(h), c.chroma * std::sin(h)};
}

double distance2(const Lab& a, const Lab& b) {
  return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

core::Color from_oklab(const Lab& lab) {
  return core::animation_rgb({lab[0], std::hypot(lab[1], lab[2]),
                              core::wrap_color_hue(std::atan2(lab[2], lab[1]) * 180.0 / std::numbers::pi), 1});
}

}  // namespace

std::vector<core::Color> recolor_to_harmony(const std::vector<core::Color>& sources,
                                            const std::vector<core::Color>& harmony,
                                            core::ColorProfile gamut) {
  std::vector<core::Color> result = sources;
  if (harmony.empty()) return result;
  std::vector<std::size_t> chromatic;
  std::vector<core::OklchColor> source_oklch;
  source_oklch.reserve(sources.size());
  for (std::size_t i = 0; i < sources.size(); ++i) {
    source_oklch.push_back(core::animation_oklch(sources[i]));
    if (!neutral(source_oklch.back(), sources[i].alpha)) chromatic.push_back(i);
  }
  if (chromatic.empty()) return result;
  std::ranges::stable_sort(chromatic, {}, [&](std::size_t i) { return source_oklch[i].hue; });
  const std::size_t members = harmony.size();
  // Group g holds a contiguous hue run; with fewer sources, each takes a member in order.
  std::vector<std::vector<std::size_t>> groups(std::min(members, chromatic.size()));
  for (std::size_t k = 0; k < chromatic.size(); ++k)
    groups[k * groups.size() / chromatic.size()].push_back(chromatic[k]);
  for (std::size_t g = 0; g < groups.size(); ++g) {
    const auto target = core::animation_oklch(harmony[g]);
    double mean_l{}, mean_c{};
    for (const auto i : groups[g]) { mean_l += source_oklch[i].lightness; mean_c += source_oklch[i].chroma; }
    mean_l /= static_cast<double>(groups[g].size());
    mean_c /= static_cast<double>(groups[g].size());
    for (const auto i : groups[g]) {
      const auto& source = source_oklch[i];
      core::OklchColor mapped{std::clamp(target.lightness + (source.lightness - mean_l), 0.0, 1.0),
                              std::max(0.0, target.chroma * (mean_c > 0 ? source.chroma / mean_c : 1.0)),
                              target.hue, 1};
      auto color = gamut_map_oklch(core::animation_rgb(mapped), gamut);
      color.alpha = sources[i].alpha;
      result[i] = color;
    }
  }
  return result;
}

std::vector<core::Color> extract_palette(const std::vector<core::Color>& pixels, std::size_t count,
                                         std::uint64_t seed) {
  std::vector<Lab> points;
  std::vector<double> weights;
  points.reserve(pixels.size());
  for (const auto& pixel : pixels) {
    if (pixel.alpha <= .05) continue;
    points.push_back(oklab(pixel));
    weights.push_back(pixel.alpha);
  }
  if (points.empty() || count == 0) return {};
  count = std::min(count, points.size());
  std::mt19937_64 random(seed);
  // k-means++ seeding.
  std::vector<Lab> centers;
  centers.push_back(points[std::uniform_int_distribution<std::size_t>(0, points.size() - 1)(random)]);
  std::vector<double> nearest(points.size(), std::numeric_limits<double>::max());
  while (centers.size() < count) {
    double total{};
    for (std::size_t i = 0; i < points.size(); ++i) {
      nearest[i] = std::min(nearest[i], distance2(points[i], centers.back()));
      total += nearest[i] * weights[i];
    }
    if (total <= 0) break;  // Fewer distinct colors than requested.
    double pick = std::uniform_real_distribution<double>(0, total)(random);
    std::size_t chosen = points.size() - 1;
    for (std::size_t i = 0; i < points.size(); ++i) {
      pick -= nearest[i] * weights[i];
      if (pick <= 0) { chosen = i; break; }
    }
    centers.push_back(points[chosen]);
  }
  std::vector<std::size_t> assignment(points.size());
  std::vector<double> mass(centers.size());
  for (int iteration = 0; iteration < 24; ++iteration) {
    bool moved{};
    for (std::size_t i = 0; i < points.size(); ++i) {
      std::size_t best{};
      double best_distance = std::numeric_limits<double>::max();
      for (std::size_t c = 0; c < centers.size(); ++c)
        if (const double d = distance2(points[i], centers[c]); d < best_distance) { best_distance = d; best = c; }
      moved = moved || assignment[i] != best || iteration == 0;
      assignment[i] = best;
    }
    std::vector<Lab> sums(centers.size(), Lab{});
    std::ranges::fill(mass, 0.0);
    for (std::size_t i = 0; i < points.size(); ++i) {
      for (int axis = 0; axis < 3; ++axis) sums[assignment[i]][axis] += points[i][axis] * weights[i];
      mass[assignment[i]] += weights[i];
    }
    for (std::size_t c = 0; c < centers.size(); ++c)
      if (mass[c] > 0) for (int axis = 0; axis < 3; ++axis) centers[c][axis] = sums[c][axis] / mass[c];
    if (!moved) break;
  }
  std::vector<std::size_t> order(centers.size());
  std::iota(order.begin(), order.end(), 0);
  std::ranges::stable_sort(order, std::greater<>{}, [&](std::size_t c) { return mass[c]; });
  std::vector<core::Color> result;
  for (const auto c : order) {
    if (mass[c] <= 0) continue;
    auto color = core::color_in_space(from_oklab(centers[c]), core::ColorSpace::srgb);
    color.red = std::clamp(color.red, 0.0, 1.0);
    color.green = std::clamp(color.green, 0.0, 1.0);
    color.blue = std::clamp(color.blue, 0.0, 1.0);
    color.alpha = 1;
    result.push_back(color);
  }
  return result;
}

}  // namespace vecto::application
