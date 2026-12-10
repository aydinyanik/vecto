#pragma once

#include "vecto/geometry/growth.hpp"
#include "point_math.hpp"
#include "spatial_hash_grid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>

namespace vecto::geometry::growth {
using core::Point;
using core::CanonicalPath;
using core::PathVerb;
using core::GrowthIntent;

using point_math::add;
using point_math::sub;
using point_math::mul;
using point_math::length;
inline Point unit(Point p) { const auto d = length(p); return d > 1e-9 ? mul(p, 1 / d) : Point{}; }
inline Point direction(double angle) { return {std::cos(angle), std::sin(angle)}; }
inline constexpr double radians = std::numbers::pi / 180;
inline bool finite(Point p) {
  return point_math::finite_point(p) && std::abs(p.x) < 1e12 && std::abs(p.y) < 1e12;
}

struct Random final {
  std::uint64_t state{};
  double next() {
    auto x = (state += 0x9e3779b97f4a7c15ULL);
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return static_cast<double>((x ^ (x >> 31)) >> 11) * 0x1.0p-53;
  }
};

struct Contour final { std::vector<Point> points; bool closed{}; };
struct State final {
  const GrowthIntent& settings;
  const GenerateEvaluationContext& context;
  GrowthResult result;
  CanonicalPath path;
  std::size_t segments{}, segment_limit{}, work{20'000'000};
  bool exhausted{};
  Random random;

  State(const GrowthIntent& p, const GenerateEvaluationContext& c, std::size_t limit)
      : settings(p), context(c), segment_limit(limit), random{static_cast<std::uint64_t>(p.seed)} {}
  void warn(std::string message) { if (!result.warning) result.warning = std::move(message); }
  bool tick() {
    if (work) { --work; return true; }
    exhausted = true;
    warn("Growth work limit reached; reduce input points or growth steps");
    return false;
  }
  double field(std::string_view name, double base, Point p, std::size_t index,
               double low = 0, double high = 100000) const {
    const double value = context.value(name, base, p, static_cast<std::uint32_t>(index));
    return std::isfinite(value) ? std::clamp(value, low, high) : base;
  }
  bool edge(Point a, Point b);
  void contour(const Contour& value);
  GrowthResult finish();
};

using Cell = HashGridCell;
using CellHash = HashGridCellHash;
class Grid final {
 public:
  explicit Grid(double size) : cells_(std::max(0.001, size)) {}
  Cell cell(Point p) const { return cells_.cell(p); }
  void insert(Point p, std::size_t index) { cells_.insert(p, index); all_.push_back(index); }
  template<class Visitor>
  void visit(Point p, double radius, State& s, Visitor visitor) const {
    const auto a = cell({p.x - radius, p.y - radius}), b = cell({p.x + radius, p.y + radius});
    // Field-expanded neighborhoods fall back to a bounded, stable index scan.
    if (static_cast<double>(b.x - a.x + 1) * static_cast<double>(b.y - a.y + 1) > 4096) {
      for (const auto i : all_) { if (!s.tick()) return; visitor(i); }
      return;
    }
    for (auto y = a.y; y <= b.y && !s.exhausted; ++y)
      for (auto x = a.x; x <= b.x && !s.exhausted; ++x) {
        if (!s.tick()) return;
        const auto* found = cells_.bucket({x, y});
        if (!found) continue;
        for (auto i : *found) { if (!s.tick()) return; visitor(i); }
      }
  }
 private:
  SpatialHashGrid cells_;
  std::vector<std::size_t> all_;
};

void network(State& s, const std::vector<Point>& points, bool shortest);
void colonize(State& s, const std::vector<Point>& points);
void aggregate(State& s, const std::vector<Point>& points);
void differential(State& s, std::vector<Contour> contours);
void physarum(State& s, const std::vector<Point>& points);
void eden(State& s, const std::vector<Point>& points);
void optimize_output(State& s);

} // namespace vecto::geometry::growth
