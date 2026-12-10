#include "animation_key_simplify.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <unordered_set>

namespace vecto::core {
namespace {
using Hull = std::array<double, 4>;
std::pair<Hull, Hull> split(const Hull& p, double t) {
  const double a = std::lerp(p[0], p[1], t), b = std::lerp(p[1], p[2], t);
  const double c = std::lerp(p[2], p[3], t), d = std::lerp(a, b, t), e = std::lerp(b, c, t);
  const double f = std::lerp(d, e, t);
  return {{p[0], a, d, f}, {f, e, c, p[3]}};
}
bool linear_time(const AnimationTrack& track, std::size_t i) {
  const auto& a = track.keys[i]; const auto& b = track.keys[i + 1];
  return a.interpolation != AnimationInterpolation::spline ||
      (!a.tangents.outgoing_control && !b.tangents.incoming_control &&
       a.tangents.outgoing_weight == 1.0 / 3.0 && b.tangents.incoming_weight == 1.0 / 3.0);
}
Hull bounds(const AnimationTrack& track, std::size_t i, double first, double last) {
  const auto& a = track.keys[i]; const auto& b = track.keys[i + 1];
  const double y0 = std::get<double>(a.value), y3 = std::get<double>(b.value);
  const double span = b.frame - a.frame;
  if (a.interpolation == AnimationInterpolation::step) return {y0, y0, y0, y0};
  double u = (first - a.frame) / span, v = (last - a.frame) / span;
  Hull hull{y0, std::lerp(y0, y3, 1.0 / 3.0), std::lerp(y0, y3, 2.0 / 3.0), y3};
  if (a.interpolation == AnimationInterpolation::spline) {
    const auto out = animation_key_control(track, i, false), in = animation_key_control(track, i + 1, true);
    hull = {y0, y0 + out.y, y3 + in.y, y3};
    if (!linear_time(track, i)) {
      u = animation_spline_parameter(out.x / span, -in.x / span, u);
      v = animation_spline_parameter(out.x / span, -in.x / span, v);
    }
  }
  hull = split(hull, std::clamp(v, 0.0, 1.0)).first;
  return split(hull, v > 0 ? std::clamp(u / v, 0.0, 1.0) : 0).second;
}
double value(const AnimationTrack& track, std::size_t i, double frame) {
  const auto& a = track.keys[i]; const auto& b = track.keys[i + 1];
  const double t = (frame - a.frame) / (b.frame - a.frame);
  if (frame == b.frame) return std::get<double>(b.value);
  if (a.interpolation == AnimationInterpolation::step) return std::get<double>(a.value);
  if (a.interpolation == AnimationInterpolation::linear)
    return std::lerp(std::get<double>(a.value), std::get<double>(b.value), t);
  return animation_spline_value(track, i, t);
}
bool within_error(const AnimationTrack& source, std::size_t s, const AnimationTrack& reduced,
    std::size_t r, double first, double last, double tolerance, std::size_t& budget, int depth = 0) {
  if (!budget) return false;
  --budget;
  const double middle = std::midpoint(first, last);
  for (double frame : {first, middle, last})
    if (std::abs(value(source, s, frame) - value(reduced, r, frame)) > tolerance) return false;
  const auto a = bounds(source, s, first, last), b = bounds(reduced, r, first, last);
  double error{};
  if (linear_time(source, s) && linear_time(reduced, r)) {
    for (std::size_t i = 0; i < a.size(); ++i) error = std::max(error, std::abs(a[i] - b[i]));
  } else {
    // Separate Bezier envelopes are conservative even for weighted/vertical handles.
    const auto [amin, amax] = std::minmax_element(a.begin(), a.end());
    const auto [bmin, bmax] = std::minmax_element(b.begin(), b.end());
    error = std::max(std::abs(*amin - *bmax), std::abs(*amax - *bmin));
  }
  if (error <= tolerance) return true;
  if (depth == 24 || middle == first || middle == last) return false;
  return within_error(source, s, reduced, r, first, middle, tolerance, budget, depth + 1) &&
      within_error(source, s, reduced, r, middle, last, tolerance, budget, depth + 1);
}
void reduce_section(const AnimationTrack& source, const AnimationTrack& working, AnimationTrack& candidate,
    std::size_t first, std::size_t last, double tolerance, std::size_t& budget, std::unordered_set<Uuid>& removed) {
  if (last - first < 2 || !budget) return;
  candidate.keys = {working.keys[first], working.keys[last]};
  bool fits = valid_animation_curve_time(candidate);
  for (std::size_t i = first; fits && i < last; ++i)
    fits = within_error(source, i, candidate, 0, source.keys[i].frame, source.keys[i + 1].frame, tolerance, budget);
  if (fits) {
    for (auto i = first + 1; i < last; ++i) removed.insert(working.keys[i].id);
  } else {
    // Divide original sections rather than repeatedly simplifying an approximation.
    const auto middle = first + (last - first) / 2;
    reduce_section(source, working, candidate, first, middle, tolerance, budget, removed);
    reduce_section(source, working, candidate, middle, last, tolerance, budget, removed);
  }
}
} // namespace

ActionResult simplify_animation_keys(const AnimationTrack& source, AnimationTrack& working,
    std::span<const Uuid> selected, double tolerance, std::size_t& budget) {
  const std::unordered_set<Uuid> chosen(selected.begin(), selected.end());
  std::unordered_set<Uuid> removed;
  auto candidate = working;
  for (std::size_t first = 0; first < working.keys.size();) {
    if (!chosen.contains(working.keys[first].id)) { ++first; continue; }
    auto end = first + 1;
    while (end < working.keys.size() && chosen.contains(working.keys[end].id)) ++end;
    reduce_section(source, working, candidate, first, end - 1, tolerance, budget, removed);
    if (!budget) return {false, "Simplify reached its curve-check budget; select a shorter section"};
    first = end;
  }
  std::erase_if(working.keys, [&](const auto& key) { return removed.contains(key.id); });
  return {true, {}};
}
} // namespace vecto::core
