#include "flip_fluid_internal.hpp"
#include <algorithm>
#include <numeric>

namespace vecto::physics::flip {
bool inside_body(Point p, const Body& body, double margin) {
  if (!body.enabled) return false;
  p = rotate(sub(p, body.center), -body.angle);
  return std::abs(p.x) < body.half_extent.x + margin &&
         std::abs(p.y) < body.half_extent.y + margin;
}
bool clip_segment(Point a, Point b, Point low, Point high, double& first, double& last) {
  first = 0; last = 1;
  for (int axis = 0; axis < 2; ++axis) {
    const double p = axis ? a.y : a.x, d = axis ? b.y - a.y : b.x - a.x;
    const double lo = axis ? low.y : low.x, hi = axis ? high.y : high.x;
    if (std::abs(d) < 1e-14) { if (p < lo || p > hi) return false; }
    else {
      double u = (lo - p) / d, v = (hi - p) / d;
      if (u > v) std::swap(u, v);
      first = std::max(first, u); last = std::min(last, v);
      if (first >= last) return false;
    }
  }
  return first < last;
}
namespace {
void cut_face(Face& face, const Body& body, double h) {
  face.location = face.center;
  Point a = face.center, b = face.center;
  if (face.axis == 0) { a.y -= h * .5; b.y += h * .5; }
  else { a.x -= h * .5; b.x += h * .5; }
  const Point local_a = rotate(sub(a, body.center), -body.angle);
  const Point local_b = rotate(sub(b, body.center), -body.angle);
  double first{}, last{};
  face.open = h;
  if (body.enabled && clip_segment(local_a, local_b, mul(body.half_extent, -1), body.half_extent, first, last)) {
    const double blocked = last - first;
    face.open = h * (1 - blocked);
    if (face.open > 1e-12) {
      const Point midpoint = add(a, mul(sub(b, a), (first + last) * .5));
      face.center = mul(sub(face.center, mul(midpoint, blocked)), 1 / (1 - blocked));
    }
  }
}
} // namespace
void set_gauges(Grid& grid, const RigidResponse& response, Metrics& metrics) {
  metrics.gauges = 0;
  for (auto& cell : grid.cells) cell.gauge = false;
  std::vector<bool> visited(grid.cells.size());
  std::vector<int> component;
  for (std::size_t seed = 0; seed < grid.cells.size(); ++seed) {
    if (!grid.cells[seed].active || visited[seed]) continue;
    component.clear(); component.push_back(static_cast<int>(seed)); visited[seed] = true;
    bool air = false;
    Wrench sum;
    for (std::size_t next = 0; next < component.size(); ++next) {
      const auto& cell = grid.cells[component[next]];
      sum.linear = add(sum.linear, cell.body.linear); sum.angular += cell.body.angular;
      for (const auto face_id : cell.faces) {
        const auto& face = grid.faces[face_id];
        if (face.open <= 1e-12) continue;
        const int neighbor = face.negative == component[next] ? face.positive : face.negative;
        if (neighbor < 0 || !grid.cells[neighbor].active) { air = true; continue; }
        if (!visited[neighbor]) { visited[neighbor] = true; component.push_back(neighbor); }
      }
    }
    // A constant pressure is a null mode only if it cannot accelerate the body.
    // Use the active constrained response, including a pinned piston-like body.
    const auto motion = response.apply(sum);
    if (!air && length(motion.linear) + std::abs(motion.angular) < 1e-12) {
      grid.cells[seed].gauge = true; ++metrics.gauges;
    }
  }
}
Stencil stencil(const Grid& grid, Point p) {
  Stencil result{};
  const auto& s = grid.settings;
  for (int axis = 0; axis < 2; ++axis) {
    const double x = p.x / s.cell_size - (axis ? .5 : 0);
    const double y = p.y / s.cell_size - (axis ? 0 : .5);
    const int left = static_cast<int>(std::floor(x)), bottom = static_cast<int>(std::floor(y));
    double total = 0;
    for (int k = 0; k < 4; ++k) {
      const int i = left + (k % 2), j = bottom + (k / 2);
      if (i < 0 || j < 0 || i >= s.columns + (axis == 0) || j >= s.rows + (axis == 1)) continue;
      const int id = axis ? grid.y_face(i, j) : grid.x_face(i, j);
      const auto& face = grid.faces[id];
      if (face.open <= 1e-12) continue;
      const bool active = (face.negative >= 0 && grid.cells[face.negative].active) ||
                          (face.positive >= 0 && grid.cells[face.positive].active);
      if (!active) continue;
      const double weight = (1 - std::abs(x - i)) * (1 - std::abs(y - j));
      result[axis][k] = {id, weight}; total += weight;
    }
    if (total > 0) for (auto& w : result[axis]) w.value /= total;
    else if(grid.boundaries) {
      result.prescribed[axis]=prescribed_boundary_axis(grid,p,axis);
      if(!result.prescribed[axis])extend_boundary_stencil(grid,p,axis,result[axis]);
      // A particle squeezed between closed faces with no open liquid face in
      // reach (e.g. under a body resting on the tank floor) has no fluid DOF on
      // this axis. It follows its bounding walls; the sweep then frees it.
      if(!result.prescribed[axis]&&std::ranges::all_of(result[axis],[](const Weight& w){return w.value<=0;}))
        result.prescribed[axis]=prescribed_boundary_axis(grid,p,axis,true);
    }
  }
  return result;
}
Point sample(const Grid& grid, const Stencil& weights, bool delta) {
  std::array<double, 2> value{};
  for (int axis = 0; axis < 2; ++axis) {
    if(weights.prescribed[axis]){value[axis]=*weights.prescribed[axis]-(delta?weights.before[axis]:0);continue;}
    for (const auto& w : weights[axis]) {
    const auto& f = grid.faces[w.face];
    value[axis] += w.value * (f.velocity - (delta ? f.before : 0));
    }
  }
  return {value[0], value[1]};
}
bool prepare(Grid& grid, const std::vector<Particle>& particles, Result& result, std::stop_token stop) {
  const auto& s = grid.settings;
  const double h = s.cell_size;
  grid.cells.assign(static_cast<std::size_t>(s.columns) * s.rows, Cell{});
  grid.faces.assign(static_cast<std::size_t>(s.columns + 1) * s.rows +
                    static_cast<std::size_t>(s.rows + 1) * s.columns, Face{});
  if(grid.boundaries)prepare_boundary_index(grid);
  for (const auto& p : particles) {
    const int x = static_cast<int>(p.position.x / h), y = static_cast<int>(p.position.y / h);
    grid.cells[y * s.columns + x].active = true;
    result.metrics.area += p.area;
  }
  // Faces and cells own their cut results, so rows are cut independently.
  for_ranges(s, static_cast<std::size_t>(s.rows), [&](std::size_t begin, std::size_t end) {
    for (int y = int(begin); y < int(end); ++y) for (int x = 0; x <= s.columns; ++x) {
      auto& f = grid.faces[grid.x_face(x, y)];
      f.negative = x ? y * s.columns + x - 1 : -1;
      f.positive = x < s.columns ? y * s.columns + x : -1;
      f.center = {x * h, (y + .5) * h};
      if(grid.boundaries)cut_boundary_face(grid,f);else cut_face(f,grid.body,h);
      if (tank_wall(s, f)) f.open = 0;
    }
  }, 8);
  for_ranges(s, static_cast<std::size_t>(s.rows + 1), [&](std::size_t begin, std::size_t end) {
    for (int y = int(begin); y < int(end); ++y) for (int x = 0; x < s.columns; ++x) {
      auto& f = grid.faces[grid.y_face(x, y)]; f.axis = 1;
      f.negative = y ? (y - 1) * s.columns + x : -1;
      f.positive = y < s.rows ? y * s.columns + x : -1;
      f.center = {(x + .5) * h, y * h};
      if(grid.boundaries)cut_boundary_face(grid,f);else cut_face(f,grid.body,h);
      if (tank_wall(s, f)) f.open = 0;
    }
  }, 8);
  for (const auto& cell : grid.cells) result.metrics.active_cells += cell.active;
  for_ranges(s, static_cast<std::size_t>(s.rows), [&](std::size_t begin, std::size_t end) {
  for (int y = int(begin); y < int(end); ++y) for (int x = 0; x < s.columns; ++x) {
    auto& cell = grid.cells[y * s.columns + x];
    cell.faces = {grid.x_face(x, y), grid.x_face(x + 1, y), grid.y_face(x, y), grid.y_face(x, y + 1)};
    if (!cell.active) continue;
    for (int k = 0; k < 4; ++k) {
      const auto& f = grid.faces[cell.faces[k]];
      const bool wall = tank_wall(s, f);
      const double sign = k % 2 ? 1 : -1;
      const double size = sign * (wall ? h : f.open);
      const Point normal = k < 2 ? Point{size, 0} : Point{0, size};
      // Close the physical cut-cell polygon by the divergence theorem. Exact
      // open-face centroids retain the real boundary's integrated torque. Unlike
      // independently clipping closed solid edges into both adjacent cells, this
      // assigns grid-aligned boundaries once, on their liquid side.
      cell.body.linear = sub(cell.body.linear, normal);
      cell.body.angular -= cross(sub(f.center, grid.body.center), normal);
      if (wall) {
        cell.wall.linear = add(cell.wall.linear, normal);
        cell.wall.angular += cross(f.center, normal);
      }
    }
    if(grid.boundaries)cut_boundary_cell(grid,std::size_t(y*s.columns+x));
  }
  }, 8);
  grid.stencils.resize(particles.size());
  for_ranges(s, particles.size(), [&](std::size_t begin, std::size_t end) {
    for (std::size_t i = begin; i < end && !stop.stop_requested(); ++i) {
      grid.stencils[i] = stencil(grid, particles[i].position);
      grid.stencils[i].before = {particles[i].velocity.x, particles[i].velocity.y};
    }
  });
  if (stop.stop_requested()) { result.cancelled = true; return false; }
  // The mass/momentum scatter stays in particle order for reproducible sums.
  for (std::size_t i = 0; i < particles.size(); ++i) {
    const auto& p = particles[i];
    for (int axis = 0; axis < 2; ++axis) {
      if(grid.stencils[i].prescribed[axis])continue;
      double sum = 0;
      for (const auto& w : grid.stencils[i][axis]) {
        auto& f = grid.faces[w.face];
        const double mass = p.area * s.density * w.value;
        f.mass += mass; f.velocity += mass * (axis ? p.velocity.y : p.velocity.x); sum += w.value;
      }
      if (sum < .99) {
        result.diagnostic = "Particle has no resolved fluid stencil at " + std::to_string(p.position.x) + "," +
            std::to_string(p.position.y) + " axis " + std::to_string(axis);
        return false;
      }
    }
  }
  for (auto& f : grid.faces) {
    if (f.mass > 0) f.velocity /= f.mass;
    f.before = f.velocity;
    if (f.open > 1e-12 && f.mass == 0 &&
        ((f.negative >= 0 && grid.cells[f.negative].active) ||
         (f.positive >= 0 && grid.cells[f.positive].active))) {
      result.diagnostic = "Unresolved liquid face requires conservative reseeding"; return false;
    }
  }
  result.metrics.scratch_bytes = grid.cells.capacity() * sizeof(Cell) + grid.faces.capacity() * sizeof(Face) +
       grid.stencils.capacity() * sizeof(Stencil) + grid.cells.size() * (8 * sizeof(double) + sizeof(int) + 1) +
       particles.size() * sizeof(Particle) + grid.faces.size() * sizeof(double) + sizeof(RigidResponse) +
       max_constraints * (sizeof(bool) + sizeof(double));
  if (result.metrics.scratch_bytes > max_scratch_bytes) {
    result.diagnostic = "FLIP scratch memory budget exhausted"; return false;
  }
  return true;
}
} // namespace vecto::physics::flip
