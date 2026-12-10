#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/point_population.hpp"
#include "primitive_point_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>

namespace vecto::core {
namespace {

std::vector<Point> hilbert_vertices(std::uint32_t order) {
  // Decode each base-four address by orienting its quadrant at each level.
  // Order n visits every vertex of a 2^n square grid exactly once; consecutive
  // vertices share an edge. Local-space extents are independent of the order.
  const std::uint32_t side = 1u << order;
  std::vector<Point> vertices;
  vertices.reserve(side * side);
  for (std::uint32_t index = 0; index < side * side; ++index) {
    std::uint32_t x{}, y{}, address = index;
    for (std::uint32_t scale = 1; scale < side; scale *= 2, address /= 4) {
      const auto right = (address / 2) & 1u;
      const auto upper = (address ^ right) & 1u;
      if (upper == 0) {
        if (right != 0) {
          x = scale - 1 - x;
          y = scale - 1 - y;
        }
        std::swap(x, y);
      }
      x += scale * right;
      y += scale * upper;
    }
    vertices.push_back({static_cast<double>(x), static_cast<double>(y)});
  }
  return vertices;
}

// Fixed, private L-systems share a streaming turtle; no expanded instruction
// strings or editable grammar become document state. X/Y are either variables
// only or forward-drawing symbols, according to the curve's construction.
struct CurveGrammar final {
  std::string_view axiom, x, y, f;
  int turn;  // multiples of 15 degrees
  bool draw_xy{};
};

CurveGrammar grammar(FractalCurveAlgorithm algorithm) {
  using enum FractalCurveAlgorithm;
  switch (algorithm) {
    case peano:
      return {"X", "XFYFX+F+YFXFY-F-XFYFX", "YFXFY-F-XFYFX+F+YFXFY", {}, 6};
    case gosper:
      return {"X", "X-Y--Y+X++XX+Y-", "+X-YY--Y-X++X+Y", {}, 4, true};
    case moore:
      return {"XFX+F+XFX", "-YF+XFX+FY-", "+XF-YFY-FX+", {}, 6};
    case sierpinski_square:
      return {"F+XF+F+XF", "XF-F+F-XF+F+XF-F+F-X", {}, {}, 6};
    case sierpinski_arrowhead:
      return {"X", "Y-X-Y", "X+Y+X", {}, 4, true};
    case dragon:
      return {"FX", "X+YF", "FX-Y", {}, 6};
    case twin_dragon:
      return {"FX+FX+", "X+YF", "FX-Y", {}, 6};
    case terdragon:
      return {"F", {}, {}, "F+F-F", 8};
    case levy_c:
      return {"F", {}, {}, "+F--F+", 3};
    case koch:
      return {"F", {}, {}, "F+F--F+F", 4};
    case koch_snowflake:
      return {"F--F--F", {}, {}, "F+F--F+F", 4};
    case minkowski:
      return {"F", {}, {}, "F+F-F-FF+F+F-F", 6};
    case hilbert: return {};
  }
  return {};
}

std::vector<Point> recursive_vertices(FractalCurveAlgorithm algorithm, std::uint32_t order) {
  const auto rule = grammar(algorithm);
  // Moore and Sierpiński start with a closed square at order one.
  if (algorithm == FractalCurveAlgorithm::moore ||
      algorithm == FractalCurveAlgorithm::sierpinski_square) --order;

  // Count segments without expanding the grammar, so low-order edits allocate
  // only their actual vertices and high-order edits never generate partial curves.
  std::array<std::size_t, 3> counts{rule.draw_xy ? 1u : 0u, rule.draw_xy ? 1u : 0u, 1u};
  const auto count = [&](std::string_view text) {
    std::size_t total{};
    for (const char symbol : text)
      total += symbol == 'X' ? counts[0] : symbol == 'Y' ? counts[1] : symbol == 'F' ? counts[2] : 0;
    return total;
  };
  for (std::uint32_t level = 0; level < order; ++level)
    counts = {rule.x.empty() ? counts[0] : count(rule.x),
              rule.y.empty() ? counts[1] : count(rule.y),
              rule.f.empty() ? counts[2] : count(rule.f)};
  const auto segments = count(rule.axiom);
  if (segments == 0 || segments > kFractalCurveMaxSegments) return {};
  std::vector<Point> vertices;
  vertices.reserve(segments + 1);
  vertices.push_back({});
  std::array<Point, 24> directions{};
  for (std::size_t i = 0; i < directions.size(); ++i) {
    const double angle = i * std::numbers::pi / 12.0;
    auto& direction = directions[i];
    direction = {std::cos(angle), std::sin(angle)};
    if (std::abs(direction.x) < 1e-12) direction.x = 0;
    if (std::abs(direction.y) < 1e-12) direction.y = 0;
  }
  int heading = algorithm == FractalCurveAlgorithm::sierpinski_arrowhead && order % 2 ? 4 : 0;
  const auto trace = [&](auto&& self, std::string_view text, std::uint32_t depth) -> void {
    for (const char symbol : text) {
      const auto replacement = symbol == 'X' ? rule.x : symbol == 'Y' ? rule.y
          : symbol == 'F' ? rule.f : std::string_view{};
      if (depth && !replacement.empty()) {
        self(self, replacement, depth - 1);
      } else if (symbol == '+') {
        heading = (heading + rule.turn) % 24;
      } else if (symbol == '-') {
        heading = (heading + 24 - rule.turn) % 24;
      } else if (symbol == 'F' || (rule.draw_xy && (symbol == 'X' || symbol == 'Y'))) {
        const auto previous = vertices.back();
        vertices.push_back({previous.x + directions[heading].x,
                            previous.y + directions[heading].y});
      }
    }
  };
  trace(trace, rule.axiom, order);
  return vertices;
}

}  // namespace

CanonicalPath make_fractal_curve_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points) {
  if (primitive.width <= 0.0 || primitive.height <= 0.0 ||
      !is_finite(primitive.width) || !is_finite(primitive.height) ||
      primitive.fractal_order < 1 || primitive.fractal_order > kFractalCurveMaxOrder ||
      !valid_fractal_curve_algorithm(primitive.fractal_algorithm)) return {};
  const auto& definition = kFractalCurveDefinitions[static_cast<std::size_t>(primitive.fractal_algorithm)];
  const auto order = std::min(primitive.fractal_order, definition.max_order);
  auto vertices = primitive.fractal_algorithm == FractalCurveAlgorithm::hilbert
      ? hilbert_vertices(order) : recursive_vertices(primitive.fractal_algorithm, order);
  if (vertices.size() < 2) return {};
  double left = vertices[0].x, right = left, top = vertices[0].y, bottom = top;
  for (const auto point : vertices) {
    left = std::min(left, point.x); right = std::max(right, point.x);
    top = std::min(top, point.y); bottom = std::max(bottom, point.y);
  }
  if (definition.closed && std::hypot(vertices.back().x - vertices.front().x,
      vertices.back().y - vertices.front().y) <= 1e-8 * std::max(right - left, bottom - top))
    vertices.pop_back();  // The canonical close verb owns the seam, including rounding.
  for (auto& point : vertices) {
    point.x = right > left ? ((point.x - left) / (right - left) - 0.5) * primitive.width : 0;
    point.y = bottom > top ? ((point.y - top) / (bottom - top) - 0.5) * primitive.height : 0;
  }
  if (points)  // Each vertex scales by the size read there.
    return per_point_polyline(primitive, *points, vertices, [&](const PrimitiveIntent& values, std::size_t index) {
      return Point{vertices[index].x / primitive.width * values.width, vertices[index].y / primitive.height * values.height};
    }, [](const PrimitiveIntent& values, std::size_t) { return values.corner_radius; }, definition.closed);
  return make_rounded_polyline(vertices,
      std::vector<double>(vertices.size(), primitive.corner_radius), definition.closed);
}

}  // namespace vecto::core
