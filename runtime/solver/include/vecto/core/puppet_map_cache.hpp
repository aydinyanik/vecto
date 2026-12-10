#pragma once

// GAME-061: puppet_map_point for a fixed set of rest points, with everything that depends
// only on the rest mesh worked out once. puppet_map_point(mesh, pose, rest) first finds
// where `rest` lies on the rest mesh (a triangle and its weights, or the outline points
// that blend in beyond it) and which placing pins reach it; none of that depends on the
// pose. PuppetMapCache records it per point, and map() then evaluates the same
// expressions in the same order as puppet_map_point, so it returns the same bits.

#include "vecto/core/puppet_mesh_data.hpp"
#include "vecto/core/puppet_solver.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::core {

class PuppetMapCache final {
 public:
  // `points` are rest points in the mesh's space; `pin_rests` are the rest points of the
  // placing pins in the order pose_puppet_part holds them (puppet_hold_part: the pins whose
  // type places, in pin order).
  void build(const PuppetMesh& mesh, std::span<const Point> points, std::span<const Point> pin_rests);
  [[nodiscard]] std::size_t size() const noexcept { return points_.size(); }
  // Whether `pose` holds its pins as the cache assumed (the same rest points, reach and
  // count). When it does not, map() falls back to puppet_map_point.
  [[nodiscard]] bool matches(const PuppetPose& pose) const noexcept;
  // puppet_map_point(mesh, pose, point `index`), bit for bit. `matched` is matches(pose).
  [[nodiscard]] Point map(const PuppetMesh& mesh, const PuppetPose& pose, std::size_t index,
                          bool matched) const noexcept;

 private:
  enum class Kind : std::uint8_t { inside, band, edge, rest };
  struct Edge {  // an outline point between two followed vertices, and its blend weight
    std::uint32_t a;
    std::uint32_t b;
    double t;
    double weight;
  };
  struct Entry {
    Kind kind;
    Point rest;
    std::array<double, 3> weights;  // inside: barycentric
    std::uint32_t first_edge;       // inside: into triangles_; band: blended outline points; edge: the nearest
    std::uint32_t edge_count;
    double total;                   // band: the sum of the blend weights
    std::uint32_t first_pin;
    std::uint32_t pin_count;
  };
  struct PinTerm {
    std::uint32_t pin;
    double weight;
  };

  [[nodiscard]] Point follow(const PuppetMesh& mesh, const PuppetPose& pose, std::uint32_t vertex,
                             Point rest) const noexcept;

  std::vector<Entry> points_;
  std::vector<std::array<std::uint32_t, 3>> triangles_;  // inside: the triangle's vertices
  std::vector<Edge> edges_;
  std::vector<PinTerm> pins_;
  std::vector<Point> pin_rests_;
  double reach_ = 0;
};

}  // namespace vecto::core
