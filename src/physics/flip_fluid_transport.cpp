#include "flip_fluid_internal.hpp"
#include <algorithm>

namespace vecto::physics::flip {
void prepare_transport(Grid& grid) {
  const auto& s = grid.settings;
  std::vector<unsigned char> known(grid.faces.size());
  std::vector<int> front;
  for (std::size_t i = 0; i < grid.faces.size(); ++i) {
    auto& f = grid.faces[i];
    f.transport = f.velocity;
    known[i] = f.mass > 0;
  }
  // Each axis is its own (columns + axis==0) x (rows + axis==1) face lattice.
  const auto neighbors = [&](int id, auto&& visit) {
    const int axis = id >= grid.y_face(0, 0), local = axis ? id - grid.y_face(0, 0) : id;
    const int columns = s.columns + (axis == 0), rows = s.rows + (axis == 1);
    const int x = local % columns, y = local / columns, base = axis ? grid.y_face(0, 0) : 0;
    if (x > 0) visit(base + local - 1);
    if (x + 1 < columns) visit(base + local + 1);
    if (y > 0) visit(base + local - columns);
    if (y + 1 < rows) visit(base + local + columns);
  };
  // Unknown open faces adjacent to known ones; extrapolation only ever reaches these.
  const auto grow = [&] {
    front.clear();
    for (int id = 0; id < static_cast<int>(known.size()); ++id) {
      if (known[id] != 1) continue;
      neighbors(id, [&](int other) {
        if (!known[other] && grid.faces[other].open > 1e-12) { known[other] = 2; front.push_back(other); }
      });
    }
  };
  // A bounded band supplies free-surface RK2 samples. It carries no mass and
  // takes no part in the pressure solve or conservative P2G/G2P transfer.
  // Zero is a legitimate extrapolated value. Each layer's mask expands by
  // adjacency, independently of the velocity's sign or magnitude.
  std::vector<double> next;
  for (int layer = 0; layer < 3; ++layer) {
    grow();
    std::ranges::sort(front);
    next.assign(front.size(), 0);
    for (std::size_t n = 0; n < front.size(); ++n) {
      double sum = 0; int count = 0;
      neighbors(front[n], [&](int other) {
        if (known[other] == 1) { sum += grid.faces[other].transport; ++count; }
      });
      next[n] = count ? sum / count : grid.faces[front[n]].transport;
    }
    for (std::size_t n = 0; n < front.size(); ++n) { grid.faces[front[n]].transport = next[n]; known[front[n]] = 1; }
  }
  for (auto& f : grid.faces) {
    if (tank_wall(s, f)) { f.transport = 0; continue; }
    const double blocked = 1 - f.open / s.cell_size;
    if (blocked <= 1e-12) continue;
    if(grid.boundaries) {
      double flux{};
      for(const auto& term:f.boundary) {
        const auto velocity=grid.boundaries->bodies[term.body].velocity;
        flux+=dot(term.jacobian.linear,velocity.linear)+term.jacobian.angular*velocity.angular;
      }
      f.transport=(1-blocked)*f.transport+flux/s.cell_size;
      continue;
    }
    const Point solid_center = mul(sub(f.location, mul(f.center, 1 - blocked)), 1 / blocked);
    const Point arm = sub(solid_center, grid.body.center);
    const Point velocity = add(grid.body.velocity, mul({-arm.y, arm.x}, grid.body.angular_velocity));
    // Advect with the full-face flux (fluid + moving solid). Renormalizing away
    // blocked MAC faces would erase wall no-penetration and compress particles.
    f.transport = (1 - blocked) * f.transport + blocked * (f.axis ? velocity.y : velocity.x);
  }
}
Point transport_velocity(const Grid& grid, Point p) {
  std::array<double, 2> value{};
  const auto& s = grid.settings;
  for (int axis = 0; axis < 2; ++axis) {
    const double x = p.x / s.cell_size - (axis ? .5 : 0);
    const double y = p.y / s.cell_size - (axis ? 0 : .5);
    const int left = static_cast<int>(std::floor(x)), bottom = static_cast<int>(std::floor(y));
    double total = 0;
    for (int k = 0; k < 4; ++k) {
      const int i = left + k % 2, j = bottom + k / 2;
      if (i < 0 || j < 0 || i >= s.columns + (axis == 0) || j >= s.rows + (axis == 1)) continue;
      const double weight = (1 - std::abs(x - i)) * (1 - std::abs(y - j));
      const auto& face = grid.faces[axis ? grid.y_face(i, j) : grid.x_face(i, j)];
      value[axis] += weight * face.transport; total += weight;
    }
    if (total > 0) value[axis] /= total;
  }
  return {value[0], value[1]};
}
} // namespace vecto::physics::flip
