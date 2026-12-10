#include "circle_packing_layout.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numbers>
#include <queue>

namespace vecto::core::circle_packing_detail {
namespace {
using Complex = std::complex<double>;
// Signed curvature and curvature-weighted center form a Descartes quadruple.
// The enclosing circle has negative curvature; emitted disks are positive.
struct OrientedCircle { double curvature{}; Complex weighted_center; };
using Quadruple = std::array<OrientedCircle, 4>;
struct Candidate {
  Quadruple circles;
  Complex center;
  double radius{};
  std::uint32_t nesting{}, sequence{};
  int reflected{-1}; // A seed disk has no gap descendants of its own.
};
struct SmallerFirst {
  bool operator()(const Candidate& a, const Candidate& b) const {
    if (a.radius != b.radius) return a.radius < b.radius;
    return a.sequence > b.sequence;
  }
};
OrientedCircle reflect(const Quadruple& circles, unsigned index) {
  OrientedCircle result{-circles[index].curvature, -circles[index].weighted_center};
  for (unsigned other = 0; other < 4; ++other) if (other != index) {
    result.curvature += 2*circles[other].curvature;
    result.weighted_center += 2.0*circles[other].weighted_center;
  }
  return result;
}
}

std::vector<Circle> apollonian(const Boundary& boundary, const GenerateModifierIntent& generator) {
  const auto& p = generator.circle_packing;
  const auto& bounds = boundary.bounds;
  const Complex center{bounds.x+bounds.width/2, bounds.y+bounds.height/2};
  // Reserve both the target's flattening error and its containment guard. This
  // keeps seeds tangent to a circular frame from being clipped by its chords.
  const auto radius = std::min(bounds.width, bounds.height)/2-p.margin-2*boundary.tolerance;
  std::vector<Circle> output;
  if (!std::isfinite(radius) || radius <= p.minimum_radius) return output;
  output.reserve(p.count);
  std::priority_queue<Candidate, std::vector<Candidate>, SmallerFirst> pending;
  constexpr std::size_t maximum_frontier = 32768;
  const auto work_limit = std::clamp(p.count*64u, 4096u, 120000u);
  std::uint32_t sequence = 0;
  const auto enqueue = [&](Quadruple circles, unsigned index, std::uint32_t nesting, bool gap) {
    const auto& circle = circles[index];
    if (!(circle.curvature > 0) || !std::isfinite(circle.curvature)) return;
    const auto r = 1/circle.curvature;
    const auto c = circle.weighted_center*r;
    if (r < p.minimum_radius || !std::isfinite(c.real()) || !std::isfinite(c.imag()) ||
        pending.size() >= maximum_frontier) return;
    pending.push({std::move(circles), c, r, nesting, sequence++, gap ? static_cast<int>(index) : -1});
  };
  const auto fill_gap = [&](Quadruple circles, unsigned index, std::uint32_t nesting) {
    const auto next = reflect(circles, index);
    // Descendants of these seeds have increasing curvature. This also stops
    // numerical reversals before they can reintroduce a parent or enclosing disk.
    for (const auto& circle : circles) if (next.curvature <= circle.curvature) return;
    circles[index] = next;
    enqueue(std::move(circles), index, nesting, true);
  };
  const double seed_ratio = 1/(1+2/std::sqrt(3.0));
  const auto seed = [&](Complex c, double r, std::uint32_t nesting, std::uint32_t identity) {
    const auto inner_radius = r*seed_ratio;
    const auto curvature = 1/inner_radius;
    const auto phase = 2*std::numbers::pi*random_unit(p.seed, identity, 17);
    Quadruple circles;
    circles[0] = {-1/r, -c/r};
    for (unsigned index = 1; index < 4; ++index) {
      const auto position = c+std::polar(r-inner_radius, phase+(index-1)*2*std::numbers::pi/3);
      circles[index] = {curvature, curvature*position};
    }
    for (unsigned index = 1; index < 4; ++index) enqueue(circles, index, nesting, false);
    for (unsigned index = 0; index < 4; ++index) fill_gap(circles, index, nesting);
  };
  seed(center, radius, p.nesting_depth, 0);
  for (std::uint32_t work = 0; !pending.empty() && work < work_limit && output.size() < p.count; ++work) {
    auto candidate = pending.top();
    pending.pop();
    if (candidate.reflected >= 0) {
      // Never reflect back across the face we just entered. The remaining three
      // faces are the disjoint smaller gaps, avoiding duplicates without rounding.
      for (unsigned index = 0; index < 4; ++index) if (index != static_cast<unsigned>(candidate.reflected))
        fill_gap(candidate.circles, index, candidate.nesting);
    }
    if (candidate.nesting && candidate.radius*seed_ratio >= p.minimum_radius) {
      // Keep the enclosing disk as well as the gasket inside it. The renderer
      // receives enclosing disks first, independently of effector/reveal indexes.
      seed(candidate.center, candidate.radius, candidate.nesting-1, candidate.sequence+1);
    }
    auto circle = contained_circle(boundary, {candidate.center.real(), candidate.center.imag()},
        candidate.radius, p.margin, static_cast<std::uint32_t>(output.size()));
    if (circle) {
      circle->nesting_level = p.nesting_depth-candidate.nesting;
      output.push_back(*circle);
    }
  }
  return output;
}
} // namespace vecto::core::circle_packing_detail
