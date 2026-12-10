#include "vecto/core/node_graph.hpp"
#include <algorithm>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
struct Vector3 final {
  double x{}, y{}, z{};
};

[[nodiscard]] bool finite(Vector3 v) noexcept {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
}  // namespace

// Vector Math follows its inputs: any Vector3 input makes it 3D (Vec2D inputs take Z = 0 and
// the result is a Vector3); otherwise it stays 2D. A Number input repeats on every axis.
std::optional<GraphValue> graph_vector_operation(PropertyGraphNodeKind kind,
    const std::vector<GraphValue>& args, std::string& error) {
  using K = PropertyGraphNodeKind;
  const auto fail = [&](const char* message) -> std::optional<GraphValue> { error = message; return {}; };
  const auto* type = graph_node_type(kind);
  if (!graph_is_vector_math(kind) || !type || args.size() != type->input_count)
    return fail("Vector Math inputs are unavailable.");
  std::array<Vector3, 3> vectors{};
  bool spatial = false;
  double scale = 1;
  for (std::size_t port = 0; port < args.size(); ++port) {
    if (!graph_input_active(kind, port)) continue;
    if (graph_vector_input(kind, port)) {
      if (const auto* point = std::get_if<Point>(&args[port])) {
        vectors[port] = {point->x, point->y, 0};
      } else if (const auto* point = std::get_if<SpatialPoint>(&args[port])) {
        vectors[port] = {point->x, point->y, point->z};
        spatial = true;
      } else if (const auto* number = std::get_if<double>(&args[port])) {
        vectors[port] = {*number, *number, *number};
      } else if (const auto* integer = std::get_if<std::int64_t>(&args[port])) {
        const auto number = double(*integer);
        vectors[port] = {number, number, number};
      } else {
        return fail("Vector Math requires Vec2D, Vector3 or Number inputs.");
      }
      if (!finite(vectors[port])) return fail("Vector Math requires finite vector inputs.");
    } else {
      const auto* value = std::get_if<double>(&args[port]);
      if (!value || !std::isfinite(*value)) return fail("Scale / IOR requires a finite Number.");
      scale = *value;
    }
  }
  // In 2D, Z stays 0 throughout, so the 3D formulas below give the 2D results.
  if (!spatial)
    for (auto& vector : vectors) vector.z = 0;
  const auto [a, b, c] = vectors;
  const auto dot = [](Vector3 p, Vector3 q) { return p.x * q.x + p.y * q.y + p.z * q.z; };
  const auto length = [](Vector3 p) { return std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z); };
  const auto scaled = [](Vector3 p, double s) { return Vector3{p.x * s, p.y * s, p.z * s}; };
  const auto difference = [](Vector3 p, Vector3 q) { return Vector3{p.x - q.x, p.y - q.y, p.z - q.z}; };
  const auto normalized = [&](Vector3 p) {
    const double size = length(p);
    return size == 0 ? Vector3{} : Vector3{p.x / size, p.y / size, p.z / size};
  };
  std::optional<double> number;
  Vector3 vector;
  switch (kind) {
    case K::vector_cross:
      // The 2D cross product is the signed Z component of A × B; in 3D it is the Vector3.
      if (!spatial) number = a.x * b.y - a.y * b.x;
      else vector = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
      break;
    case K::vector_dot: number = dot(a, b); break;
    case K::vector_distance: number = length(difference(a, b)); break;
    case K::vector_length: number = length(a); break;
    case K::vector_scale: vector = scaled(a, scale); break;
    case K::vector_normalize: vector = normalized(a); break;
    case K::vector_project: {
      const auto normal = normalized(b);
      vector = scaled(normal, dot(a, normal)); break;
    }
    case K::vector_reflect: {
      const auto normal = normalized(b);
      vector = difference(a, scaled(normal, 2 * dot(a, normal))); break;
    }
    case K::vector_refract: {
      const double d = dot(a, b), k = 1 - scale * scale * (1 - d * d);
      vector = k < 0 ? Vector3{} : difference(scaled(a, scale), scaled(b, scale * d + std::sqrt(k))); break;
    }
    case K::vector_faceforward: vector = dot(b, c) < 0 ? a : scaled(a, -1); break;
    default: {
      const auto component = [&](double x, double y, double z) {
        switch (kind) {
          case K::vector_add: return x + y;
          case K::vector_subtract: return x - y;
          case K::vector_multiply: return x * y;
          case K::vector_divide: return y == 0 ? 0. : x / y;
          case K::vector_multiply_add: return x * y + z;
          case K::vector_absolute: return std::abs(x);
          case K::vector_power: return (x < 0 && y != std::trunc(y)) || (x == 0 && y < 0) ? 0. : std::pow(x, y);
          case K::vector_sign: return x > 0 ? 1. : x < 0 ? -1. : 0.;
          case K::vector_minimum: return std::min(x, y);
          case K::vector_maximum: return std::max(x, y);
          case K::vector_round: return std::floor(x + .5);
          case K::vector_floor: return std::floor(x);
          case K::vector_ceil: return std::ceil(x);
          case K::vector_fraction: return x - std::floor(x);
          case K::vector_modulo: return y == 0 ? 0. : std::fmod(x, y);
          case K::vector_wrap: return y == z ? z : x - (y - z) * std::floor((x - z) / (y - z));
          case K::vector_snap: return y == 0 ? 0. : std::floor(x / y) * y;
          case K::vector_sine: return std::sin(x);
          case K::vector_cosine: return std::cos(x);
          case K::vector_tangent: return std::tan(x);
          default: return 0.;
        }
      };
      vector = {component(a.x, b.x, c.x), component(a.y, b.y, c.y), component(a.z, b.z, c.z)};
      break;
    }
  }
  if (number) {
    if (!std::isfinite(*number)) return fail("Vector Math result is not finite.");
    return GraphValue{*number};
  }
  if (!finite(vector)) return fail("Vector Math result is not finite.");
  if (spatial) return GraphValue{SpatialPoint{vector.x, vector.y, vector.z}};
  return GraphValue{Point{vector.x, vector.y}};
}
}  // namespace vecto::core
