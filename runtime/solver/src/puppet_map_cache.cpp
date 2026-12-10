// GAME-061: puppet_map_point with its rest-only work done once (puppet_map_cache.hpp). Every
// expression below is the one puppet_map_point and smooth_map (puppet_solver.cpp) evaluate,
// in the same order, so the results are the same bits; runtime/core's benchmark checksums
// and conformance compare them.

#include "vecto/core/puppet_map_cache.hpp"

#include "vecto/core/portable_math.hpp"

#include <algorithm>

namespace vecto::core {

void PuppetMapCache::build(const PuppetMesh& mesh, std::span<const Point> points, std::span<const Point> pin_rests) {
  points_.clear();
  triangles_.clear();
  edges_.clear();
  pins_.clear();
  pin_rests_.assign(pin_rests.begin(), pin_rests.end());
  // puppet_hold_pins reaches as far as the mesh spacing; without placing pins nothing is held.
  reach_ = mesh.spacing;
  points_.reserve(points.size());
  for (const Point rest : points) {
    Entry entry{};
    entry.rest = rest;
    entry.kind = Kind::rest;
    if (const auto at = mesh.locate(rest)) {
      entry.kind = Kind::inside;
      entry.weights = at->weights;
      entry.first_edge = static_cast<std::uint32_t>(triangles_.size());
      triangles_.push_back(mesh.triangles[at->triangle]);
    } else if (const auto nearest = mesh.nearest_boundary(rest)) {
      // As smooth_map: the outline within a band beyond the nearest point blends in.
      entry.kind = Kind::edge;
      entry.first_edge = static_cast<std::uint32_t>(edges_.size());
      edges_.push_back({nearest->a, nearest->b, nearest->t, 0});
      entry.edge_count = 1;
      const double band = std::min(nearest->distance, 3 * mesh.spacing);
      if (band > 0) {
        const auto first = static_cast<std::uint32_t>(edges_.size());
        double total = 0;
        auto add = [&](const PuppetBoundaryPoint& edge) {
          const double u = (edge.distance - nearest->distance) / band;
          if (u >= 1) return;
          const double w = (1 - u) * (1 - u);
          edges_.push_back({edge.a, edge.b, edge.t, w});
          total += w;
        };
        mesh.boundary_near(rest, nearest->distance, nearest->distance + band, add);
        if (total > 0) {
          entry.kind = Kind::band;
          entry.first_edge = first;
          entry.edge_count = static_cast<std::uint32_t>(edges_.size()) - first;
          entry.total = total;
        } else {
          edges_.resize(first);
        }
      }
    }
    entry.first_pin = static_cast<std::uint32_t>(pins_.size());
    if (reach_ > 0 && !pin_rests_.empty()) {
      for (std::size_t pin = 0; pin < pin_rests_.size(); ++pin) {
        const Point at = pin_rests_[pin];
        const double u = portable::length(rest.x - at.x, rest.y - at.y) / reach_;
        if (u >= 1) continue;
        const double v = 1 - u * u, w = v * v;
        pins_.push_back({static_cast<std::uint32_t>(pin), w});
      }
    }
    entry.pin_count = static_cast<std::uint32_t>(pins_.size()) - entry.first_pin;
    points_.push_back(entry);
  }
}

bool PuppetMapCache::matches(const PuppetPose& pose) const noexcept {
  if (pose.pins.size() != pin_rests_.size()) return false;
  if (pin_rests_.empty()) return true;
  if (!(pose.pin_reach == reach_)) return false;
  for (std::size_t pin = 0; pin < pin_rests_.size(); ++pin) {
    const Point rest = pose.pins[pin][0];
    if (!(rest.x == pin_rests_[pin].x && rest.y == pin_rests_[pin].y)) return false;
  }
  return true;
}

Point PuppetMapCache::follow(const PuppetMesh& mesh, const PuppetPose& pose, std::uint32_t vertex,
                             Point rest) const noexcept {
  const auto& l = pose.linear[vertex];
  const Point d{rest.x - mesh.rest[vertex].x, rest.y - mesh.rest[vertex].y};
  return Point{pose.positions[vertex].x + l[0] * d.x + l[1] * d.y,
               pose.positions[vertex].y + l[2] * d.x + l[3] * d.y};
}

Point PuppetMapCache::map(const PuppetMesh& mesh, const PuppetPose& pose, std::size_t index,
                          bool matched) const noexcept {
  const Entry& entry = points_[index];
  if (!matched) return puppet_map_point(mesh, pose, entry.rest);
  const Point rest = entry.rest;
  const auto along = [&](const Edge& edge) {
    const Point a = follow(mesh, pose, edge.a, rest), b = follow(mesh, pose, edge.b, rest);
    return Point{a.x + (b.x - a.x) * edge.t, a.y + (b.y - a.y) * edge.t};
  };
  Point result = rest;
  switch (entry.kind) {
    case Kind::inside: {
      const auto& triangle = triangles_[entry.first_edge];
      result = Point{};
      for (int k = 0; k < 3; ++k) {
        const Point q = follow(mesh, pose, triangle[std::size_t(k)], rest);
        result.x += entry.weights[std::size_t(k)] * q.x, result.y += entry.weights[std::size_t(k)] * q.y;
      }
      break;
    }
    case Kind::band: {
      Point sum{};
      for (std::uint32_t edge = entry.first_edge; edge < entry.first_edge + entry.edge_count; ++edge) {
        const Point q = along(edges_[edge]);
        sum.x += edges_[edge].weight * q.x, sum.y += edges_[edge].weight * q.y;
      }
      result = Point{sum.x / entry.total, sum.y / entry.total};
      break;
    }
    case Kind::edge:
      result = along(edges_[entry.first_edge]);
      break;
    case Kind::rest:
      break;
  }
  for (std::uint32_t term = entry.first_pin; term < entry.first_pin + entry.pin_count; ++term) {
    const Point offset = pose.pins[pins_[term].pin][1];
    const double w = pins_[term].weight;
    result.x += offset.x * w, result.y += offset.y * w;
  }
  return result;
}

}  // namespace vecto::core
