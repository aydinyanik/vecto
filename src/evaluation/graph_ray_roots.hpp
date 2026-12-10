#pragma once
#include <array>
#include <cstddef>

namespace vecto::core {
// A few curve parameters without heap allocation: at most four cut points plus
// three bracketed roots before deduplication.
struct GraphRayParameters final {
  std::array<double, 8> values{};
  std::size_t count{};

  void push_back(double value) noexcept {
    values[count++] = value;
  }
  // Insertion sort: the list never holds more than a handful of values.
  void sort() noexcept {
    for (std::size_t i = 1; i < count && i < values.size(); ++i) {
      const double value = values[i];
      std::size_t slot = i;
      for (; slot > 0 && values[slot - 1] > value; --slot) values[slot] = values[slot - 1];
      values[slot] = value;
    }
  }
  [[nodiscard]] double* begin() noexcept {
    return values.data();
  }
  [[nodiscard]] double* end() noexcept {
    return values.data() + count;
  }
};

// Parameters in [0, 1] where a cubic crosses a ray's line. `side` holds the signed
// distances of the four control points from that line (its Bernstein coefficients).
// The crossing is solved in parameter space, not by flattening: splitting at the
// derivative roots catches double (tangent) roots as well as three-hit cubics.
// A cubic lying on the line has no isolated crossing and returns none.
[[nodiscard]] GraphRayParameters graph_ray_cubic_roots(std::array<double, 4> side);
} // namespace vecto::core
