#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/point_identity.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/tetromino.hpp"
#include "vecto/core/hypocycloid.hpp"
#include "vecto/core/star.hpp"
#include "primitive_geometry_helpers.hpp"
#include "barcode_geometry.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

CanonicalPath make_cloud_path(const PrimitiveIntent &primitive);
CanonicalPath make_rose_path(const PrimitiveIntent &primitive, const PrimitivePointFields* points = nullptr);
CanonicalPath make_maurer_rose_path(const PrimitiveIntent &primitive, const PrimitivePointFields* points = nullptr);
CanonicalPath make_lissajous_path(const PrimitiveIntent &primitive, const PrimitivePointFields* points = nullptr);
CanonicalPath make_fractal_curve_path(const PrimitiveIntent &primitive, const PrimitivePointFields* points = nullptr);

namespace {

constexpr double kPi = 3.14159265358979323846264338327950288;

Point polar(double radius, double degrees) noexcept {
  const double angle = degrees * kPi / 180.0;
  return {radius * std::cos(angle), radius * std::sin(angle)};
}

void include(Point point, Rect& bounds, bool& first) noexcept {
  if (first) {
    bounds = {point.x, point.y, 0.0, 0.0};
    first = false;
    return;
  }
  const double right = std::max(bounds.x + bounds.width, point.x);
  const double bottom = std::max(bounds.y + bounds.height, point.y);
  bounds.x = std::min(bounds.x, point.x);
  bounds.y = std::min(bounds.y, point.y);
  bounds.width = right - bounds.x;
  bounds.height = bottom - bounds.y;
}

void append_arc_center(CanonicalPath& path, Point center, double radius,
                       double start, double sweep, bool move_to_start) {
  const std::size_t segments = std::max<std::size_t>(
      1, static_cast<std::size_t>(std::ceil(std::abs(sweep) / 90.0)));
  const double step = sweep / static_cast<double>(segments);
  Point p0 = polar(radius, start);
  p0 = {p0.x + center.x, p0.y + center.y};
  if (move_to_start) path.elements.push_back({PathVerb::move, {{p0, {}, {}}}});
  for (std::size_t index = 0; index < segments; ++index) {
    const double a0 = (start + step * static_cast<double>(index)) * kPi / 180.0;
    const double a1 = a0 + step * kPi / 180.0;
    const double k = 4.0 / 3.0 * std::tan((a1 - a0) * 0.25);
    const Point p1{center.x + radius * std::cos(a1),
                   center.y + radius * std::sin(a1)};
    const Point c1{p0.x - k * radius * std::sin(a0),
                   p0.y + k * radius * std::cos(a0)};
    const Point c2{p1.x + k * radius * std::sin(a1),
                   p1.y - k * radius * std::cos(a1)};
    path.elements.push_back({PathVerb::cubic, {{c1, c2, p1}}});
    p0 = p1;
  }
}

void append_arc(CanonicalPath& path, double radius, double start, double sweep,
                bool move_to_start) {
  append_arc_center(path, {}, radius, start, sweep, move_to_start);
}

Rect arc_bounds(double radius, double start, double sweep, bool include_center) noexcept {
  Rect bounds{};
  bool first = true;
  include(polar(radius, start), bounds, first);
  include(polar(radius, start + sweep), bounds, first);
  if (include_center) include({}, bounds, first);
  const double low = std::min(start, start + sweep);
  const double high = std::max(start, start + sweep);
  const auto included = [&](double degrees) {
    const double first_turn = std::ceil((low - degrees) / 360.0);
    return degrees + first_turn * 360.0 <= high + 1e-12;
  };
  for (const double cardinal : {0.0, 90.0, 180.0, 270.0}) {
    if (included(cardinal)) include(polar(radius, cardinal), bounds, first);
  }
  return bounds;
}

void close(CanonicalPath& path) { path.elements.push_back({PathVerb::close, {}}); }

void append_circle(CanonicalPath& path, Point center, double radius,
                   bool clockwise) {
  constexpr double k = 0.5522847498307936;
  const double direction = clockwise ? 1.0 : -1.0;
  path.elements.push_back({PathVerb::move,
                           {{{center.x, center.y - radius}, {}, {}}}});
  const std::array<Point, 4> ends{{
      {center.x + direction * radius, center.y},
      {center.x, center.y + radius},
      {center.x - direction * radius, center.y},
      {center.x, center.y - radius}}};
  Point current{center.x, center.y - radius};
  for (const auto end : ends) {
    const Point radial0{current.x - center.x, current.y - center.y};
    const Point radial1{end.x - center.x, end.y - center.y};
    const Point c1{current.x - direction * k * radial0.y,
                   current.y + direction * k * radial0.x};
    const Point c2{end.x + direction * k * radial1.y,
                   end.y - direction * k * radial1.x};
    path.elements.push_back({PathVerb::cubic, {{c1, c2, end}}});
    current = end;
  }
  close(path);
}

CanonicalPath empty_path(FillRule rule = FillRule::non_zero) {
  CanonicalPath path;
  path.fill_rule = rule;
  return path;
}

double grid_random(std::uint32_t seed, std::uint32_t line_index,
                   std::uint32_t channel) noexcept {
  std::uint32_t value = seed ^ ((line_index + 1U) * 0x9e3779b1U) ^
      ((channel + 1U) * 0x85ebca6bU);
  value = (value ^ (value >> 16U)) * 0x7feb352dU;
  value = (value ^ (value >> 15U)) * 0x846ca68bU;
  value ^= value >> 16U;
  return static_cast<double>(value) / 4294967295.0 * 2.0 - 1.0;
}

}  // namespace

std::array<Point, 2> grid_line_controls(const PrimitiveIntent& primitive,
    std::uint32_t line_index, Point start, Point end) {
  const Point center{(start.x + end.x) * 0.5, (start.y + end.y) * 0.5};
  const double scale_variation = primitive.grid_random_scale *
      (grid_random(primitive.seed, line_index, 2U) +
       primitive.grid_random_scale_bias);
  const double length_scale = std::max(0.0, 1.0 + scale_variation);
  const double radians = grid_random(primitive.seed, line_index, 3U) *
      primitive.grid_random_rotation * kPi / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  const Point offset{
      grid_random(primitive.seed, line_index, 0U) * primitive.grid_random_offset.x,
      grid_random(primitive.seed, line_index, 1U) * primitive.grid_random_offset.y};
  const auto transform = [&](Point point) {
    const double x = (point.x - center.x) * length_scale;
    const double y = (point.y - center.y) * length_scale;
    return Point{center.x + offset.x + x * cosine - y * sine,
                 center.y + offset.y + x * sine + y * cosine};
  };
  return {transform(start), transform(end)};
}

namespace {

void append_grid_line(CanonicalPath& path, const PrimitiveIntent& primitive,
                      std::uint32_t line_index, Point start, Point end,
                      Rect& bounds, bool& first) {
  const auto points = grid_line_controls(primitive, line_index, start, end);
  start = points[0]; end = points[1];
  path.elements.push_back({PathVerb::move, {{start, {}, {}}}});
  path.elements.push_back({PathVerb::line, {{end, {}, {}}}});
  include(start, bounds, first);
  include(end, bounds, first);
}

} // namespace

std::vector<SemanticPoint> grid_semantic_points(const PrimitiveIntent& p) {
  std::vector<SemanticPoint> result;
  const double x = p.width * .5, y = p.height * .5;
  std::uint32_t line{};
  const auto append = [&](std::uint32_t id, Point a, Point b) {
    const auto points = grid_line_controls(p, line, a, b);
    result.push_back({id, points[0]}); result.push_back({id + 1, points[1]});
  };
  for (std::uint32_t column = 0; column <= p.grid_x_segments; ++column, ++line) {
    if (!p.grid_vertical_lines || !p.grid_x_segments) continue;
    const double px = -x + p.width * column / p.grid_x_segments;
    append(column * 2 + 1, {px, -y}, {px, y});
  }
  for (std::uint32_t row = 0; row <= p.grid_y_segments; ++row, ++line) {
    if (!p.grid_horizontal_lines || !p.grid_y_segments) continue;
    const double py = -y + p.height * row / p.grid_y_segments;
    append(0x80000001U + row * 2, {-x, py}, {x, py});
  }
  return result;
}

std::vector<Point> primitive_outline_vertices(const PrimitiveIntent& primitive) {
  if (primitive.kind != PrimitiveKind::tetromino && (primitive.width <= 0.0 || primitive.height <= 0.0)) return {};
  const double x = primitive.width * 0.5;
  const double y = primitive.height * 0.5;
  switch (primitive.kind) {
  case PrimitiveKind::arrow: {
    const double half_shaft = std::clamp(primitive.thickness, 0.0, primitive.height) * 0.5;
    const double head = std::clamp(primitive.head_length, 0.0, primitive.double_sided ? x : primitive.width);
    const double right_shoulder = x - head;
    if (primitive.double_sided) {
      const double left_shoulder = -x + head;
      return {{-x, 0.0}, {left_shoulder, -y}, {left_shoulder, -half_shaft}, {right_shoulder, -half_shaft},
              {right_shoulder, -y}, {x, 0.0}, {right_shoulder, y}, {right_shoulder, half_shaft},
              {left_shoulder, half_shaft}, {left_shoulder, y}};
    }
    return {{-x, -half_shaft}, {right_shoulder, -half_shaft}, {right_shoulder, -y}, {x, 0.0},
            {right_shoulder, y}, {right_shoulder, half_shaft}, {-x, half_shaft}};
  }
  case PrimitiveKind::cross: {
    if (primitive.thickness <= 0.0) return {};
    const double arm_x = std::min(x, primitive.thickness * 0.5);
    const double arm_y = std::min(y, primitive.thickness * 0.5);
    return {{-arm_x, -y}, {arm_x, -y}, {arm_x, -arm_y}, {x, -arm_y}, {x, arm_y}, {arm_x, arm_y},
            {arm_x, y}, {-arm_x, y}, {-arm_x, arm_y}, {-x, arm_y}, {-x, -arm_y}, {-arm_x, -arm_y}};
  }
  case PrimitiveKind::trapezoid: {
    const double top = std::clamp(primitive.top_width, 0.0, primitive.width) * 0.5;
    return {{-top, -y}, {top, -y}, {x, y}, {-x, y}};
  }
  case PrimitiveKind::parallelogram: {
    const double shift = std::clamp(primitive.skew, -primitive.width, primitive.width) * 0.5;
    return {{-x + shift, -y}, {x + shift, -y}, {x - shift, y}, {-x - shift, y}};
  }
  case PrimitiveKind::speech_bubble: {
    const double half_tail = std::clamp(primitive.top_width, 0.0, primitive.width) * 0.5;
    const double base_offset = std::clamp(primitive.skew, -x + half_tail, x - half_tail);
    const double target_x = std::clamp(primitive.start_angle, -primitive.width * 2.0, primitive.width * 2.0);
    const double target_y = y + std::clamp(primitive.head_length, 0.0, primitive.height * 3.0);
    return {{-x, -y}, {x, -y}, {x, y}, {base_offset + half_tail, y}, {target_x, target_y},
            {base_offset - half_tail, y}, {-x, y}};
  }
  case PrimitiveKind::tetromino: {
    if (primitive.size <= 0.0) return {};
    std::vector<Point> vertices;
    for (const auto point : tetromino_outline(primitive.tetromino_shape).vertices)
      vertices.push_back({point.x * primitive.size, point.y * primitive.size});
    return vertices;
  }
  default: return {};
  }
}

double primitive_outline_radius(const PrimitiveIntent& primitive, std::size_t index) {
  // The body remains rounded, while both tail roots and its directional
  // target stay sharp and independently readable.
  if (primitive.kind == PrimitiveKind::speech_bubble && index >= 3 && index <= 5) return 0.0;
  if (primitive.kind == PrimitiveKind::tetromino)
    return std::clamp(primitive.corner_radius, 0.0, primitive.size * 0.499999);
  return std::max(0.0, primitive.corner_radius);
}

CanonicalPath make_primitive_path(const PrimitiveIntent &primitive, const PrimitivePointFields* points) {
  if (points && !points->targets.empty())
    if (auto path = make_point_field_primitive_path(primitive, *points)) return std::move(*path);
  CanonicalPath path;
  const double sweep = std::clamp(primitive.sweep_angle, -360.0, 360.0);
  switch (primitive.kind) {
  case PrimitiveKind::rectangle:
    return make_rounded_rectangle_path(primitive.width, primitive.height, primitive.corner_radius);
  case PrimitiveKind::parametric_3d: {
    const auto bounds = parametric_3d_half_extents(primitive.parametric_3d);
    return make_rounded_rectangle_path(bounds[0] * 2, bounds[1] * 2, 0);
  }
  // Sized by artboard_sized_primitive; the artboard's local frame starts top-left.
  case PrimitiveKind::background: case PrimitiveKind::material: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0) return path;
    const double w = primitive.width, h = primitive.height;
    path.elements = {{PathVerb::move, {{{0.0, 0.0}, {}, {}}}}, {PathVerb::line, {{{w, 0.0}, {}, {}}}},
                     {PathVerb::line, {{{w, h}, {}, {}}}}, {PathVerb::line, {{{0.0, h}, {}, {}}}},
                     {PathVerb::close, {}}};
    path.bounds = {0.0, 0.0, w, h};
    return path;
  }
  case PrimitiveKind::circle: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0)
      return path;
    const double rx = primitive.width * 0.5;
    const double ry = primitive.height * 0.5;
    constexpr double k = 0.5522847498307936;
    path.elements = {
        {PathVerb::move, {{{0.0, -ry}, {}, {}}}},
        {PathVerb::cubic, {{{k * rx, -ry}, {rx, -k * ry}, {rx, 0.0}}}},
        {PathVerb::cubic, {{{rx, k * ry}, {k * rx, ry}, {0.0, ry}}}},
        {PathVerb::cubic, {{{-k * rx, ry}, {-rx, k * ry}, {-rx, 0.0}}}},
        {PathVerb::cubic, {{{-rx, -k * ry}, {-k * rx, -ry}, {0.0, -ry}}}},
        {PathVerb::close, {}}};
    path.bounds = {-rx, -ry, primitive.width, primitive.height};
    return path;
  }
  case PrimitiveKind::arc: {
    if (primitive.radius <= 0.0 || sweep == 0.0)
      return path;
    append_arc(path, primitive.radius, primitive.start_angle, sweep, true);
    path.bounds =
        arc_bounds(primitive.radius, primitive.start_angle, sweep, false);
    return path;
  }
  case PrimitiveKind::pie: {
    if (primitive.radius <= 0.0 || sweep == 0.0)
      return path;
    if (std::abs(sweep) >= 360.0) {
      append_arc(path, primitive.radius, primitive.start_angle, sweep, true);
    } else {
      path.elements.push_back({PathVerb::move, {{{}, {}, {}}}});
      path.elements.push_back(
          {PathVerb::line,
           {{polar(primitive.radius, primitive.start_angle), {}, {}}}});
      append_arc(path, primitive.radius, primitive.start_angle, sweep, false);
    }
    close(path);
    path.bounds = arc_bounds(primitive.radius, primitive.start_angle, sweep,
                             std::abs(sweep) < 360.0);
    return path;
  }
  case PrimitiveKind::star:
    return make_star_path(primitive);
  case PrimitiveKind::polygon: {
    const std::uint32_t count =
        std::min<std::uint32_t>(primitive.point_count, 1024);
    if (count < 3 || primitive.radius <= 0.0)
      return path;
    std::vector<Point> vertices;
    vertices.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index)
      vertices.push_back(
          polar(primitive.radius, -90.0 + 360.0 * index / count));
    return make_rounded_polyline(
        vertices, std::vector<double>(count, primitive.corner_radius));
  }
  case PrimitiveKind::donut: {
    if (primitive.radius <= 0.0 || primitive.inner_radius <= 0.0 ||
        primitive.inner_radius >= primitive.radius)
      return empty_path(FillRule::even_odd);
    path.fill_rule = FillRule::even_odd;
    append_arc(path, primitive.radius, -90.0, 360.0, true);
    close(path);
    append_arc(path, primitive.inner_radius, -90.0, -360.0, true);
    close(path);
    path.bounds = {-primitive.radius, -primitive.radius, primitive.radius * 2.0,
                   primitive.radius * 2.0};
    return path;
  }
  case PrimitiveKind::line: {
    if (primitive.width <= 0.0)
      return path;
    const double half = primitive.width * 0.5;
    path.elements = {{PathVerb::move, {{{-half, 0.0}, {}, {}}}},
                     {PathVerb::line, {{{half, 0.0}, {}, {}}}}};
    path.bounds = {-half, 0.0, primitive.width, 0.0};
    return path;
  }
  case PrimitiveKind::arrow:
  case PrimitiveKind::cross:
  case PrimitiveKind::trapezoid:
  case PrimitiveKind::parallelogram:
  case PrimitiveKind::speech_bubble:
  case PrimitiveKind::tetromino: {
    const auto vertices = primitive_outline_vertices(primitive);
    if (vertices.empty()) return path;
    std::vector<double> radii(vertices.size());
    for (std::size_t index = 0; index < radii.size(); ++index)
      radii[index] = primitive_outline_radius(primitive, index);
    return make_rounded_polyline(vertices, radii);
  }
  case PrimitiveKind::capsule: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0)
      return path;
    const double x = primitive.width * 0.5;
    const double y = primitive.height * 0.5;
    const double radius =
        std::clamp(primitive.corner_radius, 0.0, std::min(x, y));
    constexpr double k = 0.5522847498307936;
    path.elements.push_back({PathVerb::move, {{{-x + radius, -y}, {}, {}}}});
    path.elements.push_back({PathVerb::line, {{{x - radius, -y}, {}, {}}}});
    path.elements.push_back({PathVerb::cubic,
                             {{{x - radius + k * radius, -y},
                               {x, -y + radius - k * radius},
                               {x, -y + radius}}}});
    path.elements.push_back({PathVerb::line, {{{x, y - radius}, {}, {}}}});
    path.elements.push_back({PathVerb::cubic,
                             {{{x, y - radius + k * radius},
                               {x - radius + k * radius, y},
                               {x - radius, y}}}});
    path.elements.push_back({PathVerb::line, {{{-x + radius, y}, {}, {}}}});
    path.elements.push_back({PathVerb::cubic,
                             {{{-x + radius - k * radius, y},
                               {-x, y - radius + k * radius},
                               {-x, y - radius}}}});
    path.elements.push_back({PathVerb::line, {{{-x, -y + radius}, {}, {}}}});
    path.elements.push_back({PathVerb::cubic,
                             {{{-x, -y + radius - k * radius},
                               {-x + radius - k * radius, -y},
                               {-x + radius, -y}}}});
    close(path);
    path.bounds = {-x, -y, primitive.width, primitive.height};
    return path;
  }
  case PrimitiveKind::spiral: {
    const double sweep_value =
        std::clamp(primitive.sweep_angle, -7200.0, 7200.0);
    if (primitive.radius <= 0.0 || primitive.inner_radius < 0.0 ||
        sweep_value == 0.0)
      return path;
    const std::size_t segments = std::clamp<std::size_t>(
        static_cast<std::size_t>(std::ceil(std::abs(sweep_value) / 10.0)), 8,
        2048);
    const double sweep_radians = sweep_value * kPi / 180.0;
    const double radius_delta = primitive.radius - primitive.inner_radius;
    const double handle_scale = 1.0 / (3.0 * segments);
    Rect bounds{};
    bool first = true;
    Point previous{}, previous_handle{};
    for (std::size_t index = 0; index <= segments; ++index) {
      const double t = static_cast<double>(index) / segments;
      const double radius_value = primitive.inner_radius + radius_delta * t;
      const double angle = (-90.0 + sweep_value * t) * kPi / 180.0;
      const double cosine = std::cos(angle), sine = std::sin(angle);
      const Point point{radius_value * cosine, radius_value * sine};
      // Cubic Hermite spans share the spiral's analytic tangent at each join.
      const Point handle{
          (radius_delta * cosine - radius_value * sweep_radians * sine) *
              handle_scale,
          (radius_delta * sine + radius_value * sweep_radians * cosine) *
              handle_scale};
      if (index == 0) {
        path.elements.push_back({PathVerb::move, {{point, {}, {}}}});
      } else {
        const Point c1{previous.x + previous_handle.x,
                       previous.y + previous_handle.y};
        const Point c2{point.x - handle.x, point.y - handle.y};
        path.elements.push_back({PathVerb::cubic, {{c1, c2, point}}});
        include(c1, bounds, first);
        include(c2, bounds, first);
      }
      include(point, bounds, first);
      previous = point;
      previous_handle = handle;
    }
    path.bounds = bounds;
    return path;
  }
  case PrimitiveKind::gear: {
    const std::uint32_t teeth =
        std::min<std::uint32_t>(primitive.point_count, 1024);
    if (teeth < 3 || primitive.radius <= 0.0 || primitive.inner_radius <= 0.0 ||
        primitive.inner_radius >= primitive.radius)
      return path;
    std::vector<Point> vertices;
    vertices.reserve(static_cast<std::size_t>(teeth) * 4);
    for (std::uint32_t index = 0; index < teeth * 4; ++index) {
      const bool tip = index % 4 == 1 || index % 4 == 2;
      vertices.push_back(polar(tip ? primitive.radius : primitive.inner_radius,
                               -90.0 + 90.0 * index / teeth));
    }
    path = make_rounded_polyline(vertices, std::vector<double>(vertices.size(), primitive.corner_radius));
    if (primitive.hole_radius > 0.0 &&
        primitive.hole_radius < primitive.inner_radius) {
      path.fill_rule = FillRule::even_odd;
      append_arc(path, primitive.hole_radius, -90.0, -360.0, true);
      close(path);
    }
    return path;
  }
  case PrimitiveKind::heart: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0)
      return path;
    const double x = primitive.width * 0.5;
    const double y = primitive.height * 0.5;
    const double notch =
        std::clamp(primitive.inner_radius, 0.0, primitive.height * 0.45);
    const double side_x = x * 0.42;
    const double side_y = y * 0.28;
    const double side_length = std::hypot(side_x, side_y);
    const double tip_angle = std::atan2(side_y, side_x);
    const double max_tip_round =
        side_length * 0.8 / std::tan(tip_angle);
    const double tip_round = std::clamp(
        primitive.corner_radius, 0.0,
        std::min(std::min(x, y) * 0.65, max_tip_round));
    const double sin_tip = std::sin(tip_angle);
    const double cos_tip = std::cos(tip_angle);
    const Point left{-x, -y * 0.15};
    const Point notch_point{0.0, -y + notch};

    if (tip_round <= 1.0e-12) {
      const Point tip{0.0, y};
      path.elements.push_back({PathVerb::move, {{tip, {}, {}}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{-side_x, y - side_y}, {-x, y * 0.45}, left}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{-x, -y * 0.85}, {-x * 0.42, -y}, notch_point}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{x * 0.42, -y}, {x, -y * 0.85}, {x, -y * 0.15}}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{x, y * 0.45}, {side_x, y - side_y}, tip}}});
    } else {
      // Fillet the two tangent rays of the sharp tip with a genuine circular
      // arc. The old fixed endpoint/control factors were not tangent to the
      // body curves, which made larger rounding values look like a dangling
      // blob. Keep the trim below the adjacent controls so extreme aspect
      // ratios remain finite and monotonic.
      const Point left_tip{-tip_round * sin_tip,
                           y - tip_round * sin_tip * sin_tip / cos_tip};
      const Point right_tip{-left_tip.x, left_tip.y};
      path.elements.push_back({PathVerb::move, {{left_tip, {}, {}}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{-side_x, y - side_y}, {-x, y * 0.45}, left}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{-x, -y * 0.85}, {-x * 0.42, -y}, notch_point}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{x * 0.42, -y}, {x, -y * 0.85}, {x, -y * 0.15}}}});
      path.elements.push_back(
          {PathVerb::cubic, {{{x, y * 0.45}, {side_x, y - side_y}, right_tip}}});
      const Point arc_center{0.0, y - tip_round / cos_tip};
      append_arc_center(path, arc_center, tip_round,
                        90.0 - tip_angle * 180.0 / kPi,
                        tip_angle * 360.0 / kPi, false);
    }
    close(path);
    path.bounds = {-x, -y, primitive.width, primitive.height};
    return path;
  }
  case PrimitiveKind::cloud:
    return make_cloud_path(primitive);
  case PrimitiveKind::crescent: {
    const double outer = primitive.radius;
    const double cutout = primitive.inner_radius;
    const double signed_offset = primitive.skew;
    const double offset = std::abs(signed_offset);
    if (outer <= 0.0 || cutout <= 0.0)
      return path;
    path.bounds = {-outer, -outer, outer * 2.0, outer * 2.0};
    if (cutout >= offset + outer)
      return empty_path();
    if (offset >= outer + cutout) {
      append_circle(path, {}, outer, true);
      return path;
    }
    if (offset + cutout <= outer || offset <= 1.0e-12) {
      path.fill_rule = FillRule::even_odd;
      append_circle(path, {}, outer, true);
      append_circle(path, {signed_offset, 0.0}, cutout, false);
      return path;
    }
    const double intersection_x =
        (outer * outer - cutout * cutout + offset * offset) / (2.0 * offset);
    const double intersection_y = std::sqrt(
        std::max(0.0, outer * outer - intersection_x * intersection_x));
    const double outer_angle =
        std::atan2(intersection_y, intersection_x) * 180.0 / kPi;
    const double inner_angle =
        std::acos(std::clamp((intersection_x - offset) / cutout, -1.0, 1.0)) *
        180.0 / kPi;
    append_arc_center(path, {}, outer, outer_angle, 360.0 - outer_angle * 2.0,
                      true);
    append_arc_center(path, {offset, 0.0}, cutout, -inner_angle,
                      inner_angle * 2.0 - 360.0, false);
    close(path);
    if (signed_offset < 0.0) {
      for (auto &element : path.elements)
        for (auto &point : element.points)
          point.x = -point.x;
    }
    return path;
  }
  case PrimitiveKind::teardrop: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0)
      return path;
    const double x = primitive.width * 0.5;
    const double y = primitive.height * 0.5;
    const double tip_x = std::clamp(primitive.skew, -x, x);
    const double round =
        std::clamp(primitive.corner_radius, 0.0,
                   std::min(primitive.width, primitive.height) * 0.25);
    const Point tip{tip_x, -y};
    const Point bottom{0.0, y};
    path.elements.push_back({PathVerb::move, {{tip, {}, {}}}});
    path.elements.push_back(
        {PathVerb::cubic,
         {{{tip_x - round, -y + round}, {-x, -y * 0.05}, {-x, y * 0.35}}}});
    path.elements.push_back(
        {PathVerb::cubic, {{{-x, y * 0.82}, {-x * 0.42, y}, bottom}}});
    path.elements.push_back(
        {PathVerb::cubic, {{{x * 0.42, y}, {x, y * 0.82}, {x, y * 0.35}}}});
    path.elements.push_back(
        {PathVerb::cubic,
         {{{x, -y * 0.05}, {tip_x + round, -y + round}, tip}}});
    close(path);
    path.bounds = {-x, -y, primitive.width, primitive.height};
    return path;
  }
  case PrimitiveKind::rose:
    return make_rose_path(primitive);
  case PrimitiveKind::maurer_rose:
    return make_maurer_rose_path(primitive);
  case PrimitiveKind::lissajous:
    return make_lissajous_path(primitive);
  case PrimitiveKind::fractal_curve:
    return make_fractal_curve_path(primitive);
  case PrimitiveKind::pattern_grid:
    return make_pattern_grid_path(primitive);
  case PrimitiveKind::qr_code:
    return make_qr_code_path(primitive);
  case PrimitiveKind::barcode:
    return make_barcode_path(primitive.barcode.read());
  case PrimitiveKind::hypocycloid:
    return make_hypocycloid_path(primitive);
  case PrimitiveKind::grid: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0 ||
        (!primitive.grid_vertical_lines && !primitive.grid_horizontal_lines))
      return path;
    const double left = primitive.width * -0.5;
    const double top = primitive.height * -0.5;
    Rect bounds{};
    bool first = true;
    std::uint32_t line_index{};
    for (std::uint32_t column = 0; column <= primitive.grid_x_segments;
         ++column, ++line_index) {
      if (!primitive.grid_vertical_lines || !primitive.grid_x_segments) continue;
      const double x = left + primitive.width * column /
          static_cast<double>(primitive.grid_x_segments);
      append_grid_line(path, primitive, line_index, {x, top},
                       {x, top + primitive.height}, bounds, first);
    }
    for (std::uint32_t row = 0; row <= primitive.grid_y_segments;
         ++row, ++line_index) {
      if (!primitive.grid_horizontal_lines || !primitive.grid_y_segments) continue;
      const double y = top + primitive.height * row /
          static_cast<double>(primitive.grid_y_segments);
      append_grid_line(path, primitive, line_index, {left, y},
                       {left + primitive.width, y}, bounds, first);
    }
    path.bounds = bounds;
    return path;
  }
  }
  return path;
}

}  // namespace vecto::core
