#pragma once

#include "flip_fluid.hpp"
#include "flip_fluid_boundaries.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::physics::flip {
inline Point add(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
inline Point sub(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
inline Point mul(Point a, double b) { return {a.x * b, a.y * b}; }
inline double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
inline double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
inline double length(Point a) { return std::hypot(a.x, a.y); }
inline Point rotate(Point a, double angle) {
  const double c = std::cos(angle), s = std::sin(angle);
  return {c * a.x - s * a.y, s * a.x + c * a.y};
}
using Wrench = response::Motion;
// Small batches do not amortize waking the helper lanes.
inline void for_ranges(const Settings& s, std::size_t count,
                       const std::function<void(std::size_t, std::size_t)>& body, std::size_t grain = 512) {
  if (!s.parallel || count < 2 * grain) { if (count) body(0, count); return; }
  s.parallel(count, body);
}
// The wet body's block of the shared island's symmetric constrained response.
struct RigidResponse {
  response::Response island;
  std::size_t driven{};
  Wrench apply(Wrench impulse) const { return island.apply(driven, impulse); }
};
struct Face {
  int negative{-1}, positive{-1}, axis{};
  double open{}, mass{}, velocity{}, before{}, transport{};
  Point center{}, location{};
  std::vector<BoundaryTerm> boundary;
};
// A grid-edge face is a tank wall unless its side is open; every other face
// has a cell on both sides. Face side order matches Cell::faces.
inline bool tank_wall(const Settings& s, const Face& f) {
  return (f.negative < 0 || f.positive < 0) && !s.open[std::size_t(f.axis * 2 + (f.positive < 0))];
}
// Keeps a position inside the walled tank sides; open sides let it leave.
inline Point clamp_to_tank(const Settings& s, Point p, double epsilon) {
  const double width = s.columns * s.cell_size, height = s.rows * s.cell_size;
  if (!s.open[0]) p.x = std::max(p.x, epsilon);
  if (!s.open[1]) p.x = std::min(p.x, width - epsilon);
  if (!s.open[2]) p.y = std::max(p.y, epsilon);
  if (!s.open[3]) p.y = std::min(p.y, height - epsilon);
  return p;
}
inline bool inside_tank(const Settings& s, Point p) {
  return p.x > 0 && p.y > 0 && p.x < s.columns * s.cell_size && p.y < s.rows * s.cell_size;
}
struct Cell {
  bool active{}, gauge{};
  // Granular only: particle area over open area, and the admissible flux
  // (m²/s) the pressure solve enforces instead of zero divergence.
  double fill{}, target{};
  std::array<int, 4> faces{}; // left, right, bottom, top
  Wrench body{}, wall{};
  std::vector<BoundaryTerm> boundary;
};
struct Weight { int face{}; double value{}; };
struct Stencil {
  std::array<std::array<Weight,4>,2> weights{};
  std::array<std::optional<double>,2> prescribed{};
  std::array<double,2> before{};
  auto& operator[](int axis){return weights[axis];}
  const auto& operator[](int axis)const{return weights[axis];}
};
struct Grid {
  const Settings& settings;
  Body body;
  std::vector<Cell> cells;
  std::vector<Face> faces;
  std::vector<Stencil> stencils;
  const Boundaries* boundaries{};
  std::vector<std::vector<std::size_t>> boundary_cells;
  int x_face(int x, int y) const { return y * (settings.columns + 1) + x; }
  int y_face(int x, int y) const {
    return (settings.columns + 1) * settings.rows + y * settings.columns + x;
  }
};
// Keeps a thread's multi-megabyte grid arrays across substeps instead of
// reallocating and faulting them in each time. prepare() resets every entry.
class GridStorageLease {
 public:
  explicit GridStorageLease(Grid& grid) : grid_(grid) {
    auto& kept = storage();
    grid.cells.swap(kept.cells); grid.faces.swap(kept.faces);
    grid.stencils.swap(kept.stencils); grid.boundary_cells.swap(kept.boundary_cells);
  }
  ~GridStorageLease() {
    auto& kept = storage();
    kept.cells.swap(grid_.cells); kept.faces.swap(grid_.faces);
    kept.stencils.swap(grid_.stencils); kept.boundary_cells.swap(grid_.boundary_cells);
  }
  GridStorageLease(const GridStorageLease&) = delete;
  GridStorageLease& operator=(const GridStorageLease&) = delete;
 private:
  struct Storage {
    std::vector<Cell> cells;
    std::vector<Face> faces;
    std::vector<Stencil> stencils;
    std::vector<std::vector<std::size_t>> boundary_cells;
  };
  static Storage& storage() { thread_local Storage kept; return kept; }
  Grid& grid_;
};
bool clip_segment(Point a, Point b, Point low, Point high, double& first, double& last);
bool prepare(Grid&, const std::vector<Particle>&, Result&, std::stop_token);
void set_gauges(Grid&, const RigidResponse&, Metrics&);
bool project(Grid&, Result&, const response::Island&, std::stop_token);
bool project_fixed(Grid&, const RigidResponse&, Result&, std::stop_token);
Point sample(const Grid&, const Stencil&, bool delta);
Stencil stencil(const Grid&, Point);
void prepare_transport(Grid&);
Point transport_velocity(const Grid&, Point);
void prepare_boundary_index(Grid&);
void cut_boundary_face(Grid&,Face&);
void cut_boundary_cell(Grid&,std::size_t);
void extend_boundary_stencil(const Grid&,Point,int,std::array<Weight,4>&);
// `wedged` also lets a sliver between moving walls follow their mean normal velocity.
std::optional<double> prescribed_boundary_axis(const Grid&,Point,int,bool wedged=false);
bool project_boundaries(Grid&,Boundaries&,BoundaryResult&,std::stop_token);
} // namespace vecto::physics::flip
