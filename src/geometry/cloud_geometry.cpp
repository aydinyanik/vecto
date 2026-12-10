#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/point_identity.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace vecto::core {
namespace {

constexpr double kPi = 3.14159265358979323846264338327950288;

struct CloudCircle final {
  Point center{};
  double radius{};
};

struct CloudTransition final {
  Point left_point{};
  Point right_point{};
  Point control_left{};
  Point control_right{};
  double left_angle{};
  double right_angle{};
  bool connector{};
  bool tangent{};
};

Point polar(double radius, double degrees) noexcept {
  const double angle = degrees * kPi / 180.0;
  return {radius * std::cos(angle), radius * std::sin(angle)};
}

void append_arc_center(CanonicalPath &path, Point center, double radius,
                       double start, double sweep) {
  const std::size_t segments = std::max<std::size_t>(
      1, static_cast<std::size_t>(std::ceil(std::abs(sweep) / 90.0)));
  const double step = sweep / static_cast<double>(segments);
  Point p0 = polar(radius, start);
  p0 = {p0.x + center.x, p0.y + center.y};
  for (std::size_t index = 0; index < segments; ++index) {
    const double a0 = (start + step * static_cast<double>(index)) * kPi / 180.0;
    const double a1 = a0 + step * kPi / 180.0;
    const double handle = 4.0 / 3.0 * std::tan((a1 - a0) * 0.25);
    const Point p1{center.x + radius * std::cos(a1),
                   center.y + radius * std::sin(a1)};
    const Point c1{p0.x - handle * radius * std::sin(a0),
                   p0.y + handle * radius * std::cos(a0)};
    const Point c2{p1.x + handle * radius * std::sin(a1),
                   p1.y - handle * radius * std::cos(a1)};
    path.elements.push_back({PathVerb::cubic, {{c1, c2, p1}}});
    p0 = p1;
  }
}

std::uint32_t cloud_hash(std::uint32_t value) noexcept {
  value ^= value >> 16;
  value *= 0x7feb352dU;
  value ^= value >> 15;
  value *= 0x846ca68bU;
  return value ^ (value >> 16);
}

double cloud_unit_noise(std::uint32_t seed, std::uint32_t index) noexcept {
  return static_cast<double>(cloud_hash(seed ^ (index * 0x9e3779b9U))) /
         static_cast<double>(std::numeric_limits<std::uint32_t>::max());
}

double cloud_angle(Point center, Point point) noexcept {
  double result =
      std::atan2(point.y - center.y, point.x - center.x) * 180.0 / kPi;
  if (result < 0.0)
    result += 360.0;
  return result;
}

Point circle_point(const CloudCircle &circle, double angle) noexcept {
  const auto offset = polar(circle.radius, angle);
  return {circle.center.x + offset.x, circle.center.y + offset.y};
}

CloudTransition transition_between(const CloudCircle &left,
                                   const CloudCircle &right) noexcept {
  const Point delta{right.center.x - left.center.x,
                    right.center.y - left.center.y};
  const double distance = std::hypot(delta.x, delta.y);
  const double radii = left.radius + right.radius;
  CloudTransition result;
  if (distance <= 1.0e-12) {
    result.left_point =
        result.right_point = {left.center.x, left.center.y - left.radius};
  } else if (distance < radii - 1.0e-10) {
    const double along = (left.radius * left.radius -
                          right.radius * right.radius + distance * distance) /
                         (2.0 * distance);
    const double height =
        std::sqrt(std::max(0.0, left.radius * left.radius - along * along));
    const Point base{left.center.x + delta.x * along / distance,
                     left.center.y + delta.y * along / distance};
    const Point perpendicular{-delta.y / distance, delta.x / distance};
    const Point first{base.x + perpendicular.x * height,
                      base.y + perpendicular.y * height};
    const Point second{base.x - perpendicular.x * height,
                       base.y - perpendicular.y * height};
    result.left_point = result.right_point =
        first.y < second.y ? first : second;
  } else {
    // The upper common tangent bridges any gap that cannot be closed by
    // overlap at the requested width, height, and authored lobe count.
    const double distance_squared = distance * distance;
    const Point normal{2.0 * delta.x * delta.y / distance_squared,
                       (delta.y * delta.y - delta.x * delta.x) /
                           distance_squared};
    result.left_point = {left.center.x + left.radius * normal.x,
                         left.center.y + left.radius * normal.y};
    result.right_point = {right.center.x + right.radius * normal.x,
                          right.center.y + right.radius * normal.y};
    result.tangent = true;
  }
  result.left_angle = cloud_angle(left.center, result.left_point);
  result.right_angle = cloud_angle(right.center, result.right_point);
  return result;
}

std::vector<CloudCircle> cloud_controls(const PrimitiveIntent &primitive) {
  if (primitive.width <= 0.0 || primitive.height <= 0.0)
    return {};

  const std::uint32_t count =
      std::clamp<std::uint32_t>(primitive.point_count, 3, 64);
  const double half_width = primitive.width * 0.5;
  const double baseline = primitive.height * 0.5;
  const double maximum_radius = std::min(baseline, half_width);
  const double irregularity = std::clamp(primitive.inner_radius, 0.0, 0.75);

  std::vector<double> scales(count);
  double largest_scale{};
  for (std::uint32_t index = 0; index < count; ++index) {
    const double t =
        static_cast<double>(index) / static_cast<double>(count - 1);
    const double profile = 0.55 + 0.45 * std::pow(std::sin(kPi * t), 0.75);
    const double noise = cloud_unit_noise(primitive.seed, index) * 2.0 - 1.0;
    scales[index] =
        std::clamp(profile * (1.0 + noise * irregularity * 0.5), 0.42, 1.0);
    largest_scale = std::max(largest_scale, scales[index]);
  }
  for (auto &scale : scales)
    scale /= largest_scale;

  std::vector<CloudCircle> circles(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    circles[index].radius = maximum_radius * scales[index];
    circles[index].center.y = baseline - circles[index].radius;
  }
  circles.front().center.x = -half_width + circles.front().radius;
  circles.back().center.x = half_width - circles.back().radius;

  // Proportional spacing guarantees adjacent overlap whenever this aspect
  // ratio can be covered by the authored number of circles.
  std::vector<double> capacities(count - 1);
  double total_capacity{};
  for (std::size_t index = 0; index + 1 < circles.size(); ++index) {
    capacities[index] =
        2.0 * std::sqrt(circles[index].radius * circles[index + 1].radius);
    total_capacity += capacities[index];
  }
  const double center_span = circles.back().center.x - circles.front().center.x;
  double center_x = circles.front().center.x;
  for (std::size_t index = 1; index + 1 < circles.size(); ++index) {
    center_x += center_span * capacities[index - 1] / total_capacity;
    circles[index].center.x = center_x;
  }
  return circles;
}

} // namespace

std::vector<SemanticPoint> cloud_semantic_points(const PrimitiveIntent& primitive) {
  std::vector<SemanticPoint> result;
  for (const auto& circle : cloud_controls(primitive))
    result.push_back({static_cast<std::uint32_t>(result.size() + 1), circle.center});
  return result;
}

CanonicalPath make_cloud_path(const PrimitiveIntent &primitive) {
  CanonicalPath path;
  const auto circles = cloud_controls(primitive);
  if (circles.empty()) return path;
  const double half_width = primitive.width * .5, baseline = primitive.height * .5;
  const double maximum_radius = std::min(baseline, half_width);

  // Elide only disposable circles that are fully hidden by their neighbors;
  // this avoids reversed envelope arcs at dense lobe counts.
  std::vector<CloudCircle> visible;
  visible.reserve(circles.size());
  for (const auto &circle : circles) {
    visible.push_back(circle);
    while (visible.size() >= 3) {
      const std::size_t last = visible.size() - 1;
      const auto incoming =
          transition_between(visible[last - 2], visible[last - 1]);
      const auto outgoing =
          transition_between(visible[last - 1], visible[last]);
      if (outgoing.left_angle > incoming.right_angle + 1.0e-8)
        break;
      visible.erase(visible.end() - 2);
    }
  }

  std::vector<CloudTransition> transitions;
  transitions.reserve(visible.size() - 1);
  for (std::size_t index = 0; index + 1 < visible.size(); ++index)
    transitions.push_back(
        transition_between(visible[index], visible[index + 1]));

  const double smoothing = std::clamp(primitive.corner_radius * 0.3, 0.0,
                                      std::min(half_width, baseline));
  for (std::size_t index = 0; index < transitions.size(); ++index) {
    auto &transition = transitions[index];
    if (transition.tangent || smoothing <= 0.0)
      continue;
    const double previous =
        index == 0 ? 90.0 : transitions[index - 1].right_angle;
    const double next = index + 1 == transitions.size()
                            ? 450.0
                            : transitions[index + 1].left_angle;
    const double left_trim =
        std::min({smoothing / visible[index].radius * 180.0 / kPi,
                  (transition.left_angle - previous) * 0.35, 32.0});
    const double right_trim =
        std::min({smoothing / visible[index + 1].radius * 180.0 / kPi,
                  (next - transition.right_angle) * 0.35, 32.0});
    if (left_trim <= 1.0e-8 || right_trim <= 1.0e-8)
      continue;

    transition.left_angle -= left_trim;
    transition.right_angle += right_trim;
    transition.left_point = circle_point(visible[index], transition.left_angle);
    transition.right_point =
        circle_point(visible[index + 1], transition.right_angle);
    const double handle =
        std::hypot(transition.right_point.x - transition.left_point.x,
                   transition.right_point.y - transition.left_point.y) /
        3.0;
    const double left_radians = transition.left_angle * kPi / 180.0;
    const double right_radians = transition.right_angle * kPi / 180.0;
    transition.control_left = {
        transition.left_point.x - std::sin(left_radians) * handle,
        transition.left_point.y + std::cos(left_radians) * handle};
    transition.control_right = {
        transition.right_point.x + std::sin(right_radians) * handle,
        transition.right_point.y - std::cos(right_radians) * handle};
    transition.connector = true;
  }

  const Point left_bottom{visible.front().center.x, baseline};
  const Point right_bottom{visible.back().center.x, baseline};
  path.elements.push_back({PathVerb::move, {{left_bottom, {}, {}}}});
  path.elements.push_back({PathVerb::line, {{right_bottom, {}, {}}}});
  for (std::size_t reverse = visible.size(); reverse-- > 0;) {
    const double start = reverse + 1 == visible.size()
                             ? 90.0
                             : transitions[reverse].left_angle - 360.0;
    const double end =
        reverse == 0 ? -270.0 : transitions[reverse - 1].right_angle - 360.0;
    append_arc_center(path, visible[reverse].center, visible[reverse].radius,
                      start, end - start);
    if (reverse == 0)
      continue;

    const auto &transition = transitions[reverse - 1];
    if (transition.connector) {
      path.elements.push_back(
          {PathVerb::cubic,
           {{transition.control_right, transition.control_left,
             transition.left_point}}});
    } else if (transition.tangent) {
      path.elements.push_back(
          {PathVerb::line, {{transition.left_point, {}, {}}}});
    }
  }
  path.elements.push_back({PathVerb::close, {}});
  const double top = baseline - maximum_radius * 2.0;
  path.bounds = {-half_width, top, primitive.width, baseline - top};
  return path;
}

} // namespace vecto::core
