#include "circle_packing_layout.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>

namespace vecto::core::circle_packing_detail {
double random_unit(std::uint32_t seed, std::uint32_t index, std::uint32_t channel) {
  auto h = seed ^ ((index + 1) * 0x9e3779b1u) ^ ((channel + 1) * 0x85ebca6bu);
  h = (h ^ (h >> 16)) * 0x21f0aaadu;
  h = (h ^ (h >> 15)) * 0x735a2d97u;
  return double(h ^ (h >> 15)) / 4294967296.0;
}
double field_value(const FieldStackSampler& sampler, const GenerateModifierIntent& generator,
    Point center, std::uint32_t identity) {
  if (!sampler) return 1;
  const auto value = sampler(center, identity,
      {nullptr, 0, &generator.id, generator.cloner_components, identity},
      {identity, generator.circle_packing.count});
  return std::isfinite(value) ? std::clamp(value, 0.0, 1.0) : 0;
}
Boundary make_boundary(std::span<const DrawItem> items, AffineTransform inverse) {
  Boundary boundary;
  boundary.contours = flatten_point_reference(items, inverse, EvaluationQuality::final);
  std::erase_if(boundary.contours, [](const auto& contour) { return !contour.closed || contour.points.size() < 4; });
  double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left;
  for (const auto& contour : boundary.contours) for (const auto point : contour.points) {
    left = std::min(left, point.x); top = std::min(top, point.y);
    right = std::max(right, point.x); bottom = std::max(bottom, point.y);
  }
  if (!boundary.contours.empty()) boundary.bounds = {left, top, right-left, bottom-top};
  return boundary;
}
namespace {
struct Clearance {
  double distance{}, tangent{};
  Point closest;
};
Clearance clearance(const Boundary& boundary, Point point) {
  double best = std::numeric_limits<double>::infinity(), tangent = 0;
  Point closest;
  for (const auto& contour : boundary.contours) for (std::size_t i = 1; i < contour.points.size(); ++i) {
    const auto a = contour.points[i-1], b = contour.points[i];
    const auto dx = b.x-a.x, dy = b.y-a.y, length = dx*dx+dy*dy;
    if (length < 1e-20) continue;
    const auto t = std::clamp(((point.x-a.x)*dx+(point.y-a.y)*dy)/length, 0.0, 1.0);
    const auto x = point.x-a.x-t*dx, y = point.y-a.y-t*dy, distance = x*x+y*y;
    if (distance < best) {
      best = distance; tangent = std::atan2(dy, dx);
      closest = {a.x+t*dx, a.y+t*dy};
    }
  }
  return {std::sqrt(best)-boundary.tolerance, tangent, closest};
}
struct Candidate { Point center; double radius{}; };

// The contact geometry depends on radius, and a spatial Field depends on the
// resulting center. Solve both together instead of moving a circle after sampling
// its size. Discontinuous Fields may have no consistent contact at this location.
template<class Position>
std::optional<Candidate> solve_contact(double minimum, double maximum,
    const FieldStackSampler& field, const GenerateModifierIntent& generator,
    std::uint32_t identity, Position position) {
  if (minimum > maximum) return {};
  if (!field) return Candidate{position(maximum), maximum};
  const auto error = [&](double r) {
    return r-maximum*field_value(field, generator, position(r), identity);
  };
  const auto tolerance = std::max(1e-10, maximum*1e-12);
  auto low = minimum, high = maximum;
  if (std::abs(error(high)) <= tolerance) return Candidate{position(high), high};
  if (error(low) > tolerance) return {};
  for (unsigned iteration = 0; iteration < 48; ++iteration) {
    const auto r = (low+high)/2, residual = error(r);
    if (std::abs(residual) <= tolerance) return Candidate{position(r), r};
    if (residual < 0) low = r; else high = r;
  }
  return {};
}

std::optional<Candidate> pair_contact(const Circle& a, const Circle& b, double nominal,
    double gap, double side, const FieldStackSampler& field,
    const GenerateModifierIntent& generator, std::uint32_t identity) {
  const auto dx = b.center.x-a.center.x, dy = b.center.y-a.center.y;
  const auto distance = std::hypot(dx, dy);
  if (distance <= 1e-12) return {};
  const auto minimum = std::max(0.0, (distance-a.radius-b.radius-2*gap)/2);
  return solve_contact(minimum, nominal, field, generator, identity, [&](double r) {
    const auto reach = a.radius+gap+r;
    const auto along = (distance+(a.radius-b.radius)*(a.radius+b.radius+2*(gap+r))/distance)/2;
    const auto height = side*std::sqrt(std::max(0.0, reach*reach-along*along));
    return Point{a.center.x+(along*dx-height*dy)/distance,
                 a.center.y+(along*dy+height*dx)/distance};
  });
}
}
std::optional<Circle> contained_circle(const Boundary& boundary, Point center, double radius,
    double margin, std::uint32_t identity) {
  if (!point_reference_contains(boundary.contours, center)) return {};
  const auto edge = clearance(boundary, center);
  if (edge.distance+1e-9 < radius+margin) return {};
  return Circle{center, radius, edge.tangent, edge.distance, identity};
}
std::vector<Circle> pack(const Boundary& boundary, const GenerateModifierIntent& generator,
    const FieldStackSampler& radius_field, const FieldStackSampler& mask_field) {
  const auto& p = generator.circle_packing;
  const bool dense = p.layout == CirclePackingLayout::dense;
  const FieldStackSampler unmodulated;
  const auto& layout_radius = dense ? radius_field : unmodulated;
  const auto& layout_mask = dense ? mask_field : unmodulated;
  const auto maximum = p.maximum_radius, minimum = std::min(p.minimum_radius, maximum);
  const auto& b = boundary.bounds;
  std::vector<Circle> circles;
  if (b.width <= 0 || b.height <= 0 || !std::isfinite(b.width+b.height)) return circles;
  // Circles never exceed maximum; neighboring cells are sufficient for exact
  // pairwise separation. Cell coordinates are relative to target bounds.
  const auto cell = std::max(2*maximum+p.gap, std::max(b.width, b.height)/1000000.0);
  using Cell = std::pair<std::int64_t, std::int64_t>;
  std::map<Cell, std::vector<std::size_t>> grid;
  const auto bucket = [&](Point v) -> Cell {
    return {std::int64_t(std::floor((v.x-b.x)/cell)), std::int64_t(std::floor((v.y-b.y)/cell))};
  };
  const auto nearby = [&](Point center, int reach, auto visit) {
    const auto key = bucket(center);
    for (int y = -reach; y <= reach; ++y) for (int x = -reach; x <= reach; ++x) {
      const auto found = grid.find({key.first+x, key.second+y});
      if (found == grid.end()) continue;
      for (const auto index : found->second) if (!visit(index)) return;
    }
  };
  const auto contact_candidate = [&](double nominal, std::uint32_t candidate,
                                     std::uint32_t failures) -> std::optional<Candidate> {
    const auto identity = static_cast<std::uint32_t>(circles.size());
    if (circles.empty() || (failures >= 32 && candidate%8 == 0)) {
      // Seed against a boundary, including holes/disconnected filled regions,
      // rather than accepting an isolated circle in arbitrary free space.
      const Point seed{b.x+b.width*random_unit(p.seed, candidate, 0),
                       b.y+b.height*random_unit(p.seed, candidate, 1)};
      if (!point_reference_contains(boundary.contours, seed)) return {};
      const auto edge = clearance(boundary, seed);
      const auto dx = seed.x-edge.closest.x, dy = seed.y-edge.closest.y;
      const auto length = std::hypot(dx, dy);
      if (length <= 1e-12) return {};
      const auto contact = solve_contact(0, nominal, layout_radius, generator, identity, [&](double r) {
        const auto distance = (r+p.margin+boundary.tolerance)/length;
        return Point{edge.closest.x+dx*distance, edge.closest.y+dy*distance};
      });
      if (contact && contact->radius > 1e-6 &&
          random_unit(p.seed, identity, 9) < field_value(layout_mask, generator, contact->center, identity))
        return contact;
      // A Field can isolate an interior island from every target edge. Seed that
      // island at its sampled size, then grow its own tangent contact front.
      if (layout_radius || layout_mask)
        return Candidate{seed, nominal*field_value(layout_radius, generator, seed, identity)};
      return {};
    }
    // Alternate the whole population with its growing edge. Pair contacts fill
    // interstices; single contacts advance the front when no suitable pair exists.
    const auto first = candidate%2 && circles.size() > 64 ? circles.size()-64 : 0;
    const auto index = first+std::size_t(random_unit(p.seed, candidate, 3)*(circles.size()-first));
    const auto& anchor = circles[index];
    if (candidate%3 != 0) {
      std::optional<std::size_t> partner;
      double best = 2;
      nearby(anchor.center, 2, [&](std::size_t other) {
        if (other == index) return true;
        const auto& next = circles[other];
        if (std::hypot(anchor.center.x-next.center.x, anchor.center.y-next.center.y) >
            anchor.radius+next.radius+2*(nominal+p.gap)) return true;
        const auto priority = random_unit(p.seed^candidate, static_cast<std::uint32_t>(other), 4);
        if (priority < best) { best = priority; partner = other; }
        return true;
      });
      if (partner) return pair_contact(anchor, circles[*partner], nominal, p.gap,
          random_unit(p.seed, candidate, 5) < .5 ? -1 : 1, layout_radius, generator, identity);
    }
    const auto angle = 2*std::numbers::pi*random_unit(p.seed, candidate, 6);
    return solve_contact(0, nominal, layout_radius, generator, identity, [&](double r) {
      const auto distance = anchor.radius+p.gap+r;
      return Point{anchor.center.x+std::cos(angle)*distance, anchor.center.y+std::sin(angle)*distance};
    });
  };
  const auto stages = p.sizes == CirclePackingSizes::uniform ? 1u : 32u;
  const auto budget = std::clamp(p.count*100u, 4096u, 120000u);
  const auto attempts = budget/stages;
  std::uint32_t candidate = 0;
  circles.reserve(p.count);
  for (unsigned stage = 0; stage < stages && circles.size() < p.count; ++stage) {
    const auto ratio = stages == 1 ? 1.0 : std::pow(1-double(stage)/(stages-1), std::exp2(-2*p.size_bias));
    const auto nominal = minimum+(maximum-minimum)*ratio;
    std::uint32_t failures = 0;
    for (unsigned attempt = 0; attempt < attempts && circles.size() < p.count; ++attempt, ++candidate) {
      ++failures;
      const auto proposed = contact_candidate(nominal, candidate, failures);
      if (!proposed) continue;
      const auto [center, radius] = *proposed;
      const auto identity = static_cast<std::uint32_t>(circles.size());
      if (!point_reference_contains(boundary.contours, center)) continue;
      if (random_unit(p.seed, identity, 9) >= field_value(layout_mask, generator, center, identity)) continue;
      if (radius <= 1e-6) continue;
      const auto edge = clearance(boundary, center);
      const auto tolerance = std::max(1e-9, maximum*1e-12);
      if (edge.distance+tolerance < radius+p.margin) continue;
      const auto depth = std::clamp((edge.distance-radius-p.margin)/std::max(maximum*3, 1.0), 0.0, 1.0);
      const auto preference = p.boundary_bias >= 0 ? 1-depth : depth;
      if (random_unit(p.seed, candidate, 2) > 1-std::abs(p.boundary_bias)*.98*(1-preference)) continue;
      bool collides = false;
      nearby(center, 1, [&](std::size_t index) {
        const auto& other = circles[index];
        collides = std::hypot(center.x-other.center.x, center.y-other.center.y)+tolerance < radius+other.radius+p.gap;
        return !collides;
      });
      if (collides) continue;
      grid[bucket(center)].push_back(circles.size());
      circles.push_back({center, radius, edge.tangent, edge.distance, identity});
      failures = 0;
    }
  }
  return circles;
}
} // namespace vecto::core::circle_packing_detail
