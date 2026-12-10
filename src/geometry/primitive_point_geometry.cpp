#include "primitive_point_geometry.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/hypocycloid.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {

CanonicalPath make_rose_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points);
CanonicalPath make_maurer_rose_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points);
CanonicalPath make_lissajous_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points);
CanonicalPath make_fractal_curve_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points);

namespace {

constexpr double kPi = std::numbers::pi;

Point polar(double radius, double degrees) noexcept {
  const double angle = degrees * kPi / 180.0;
  return {radius * std::cos(angle), radius * std::sin(angle)};
}

// A circle of radius `radius(values)` from `start` turning by `turn` radians.
template <class Radius>
void append_point_field_circle(CanonicalPath& path, const PrimitiveIntent& primitive,
                               const PrimitivePointFields& fields, Radius radius, double turn) {
  append_point_field_curve(path, primitive, fields, [&](const PrimitiveIntent& values, double angle) {
    const double r = radius(values), cosine = std::cos(angle), sine = std::sin(angle);
    return std::pair{Point{r * cosine, r * sine}, Point{-r * sine, r * cosine}};
  }, -kPi / 2.0, -kPi / 2.0 + turn, 4);
  path.elements.push_back({PathVerb::close, {}});
}

// The point at element `index`'s start of every element: where the pen is.
std::vector<Point> element_starts(const CanonicalPath& path) {
  std::vector<Point> starts(path.elements.size());
  Point current{}, contour{};
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    starts[index] = current;
    const auto& element = path.elements[index];
    switch (element.verb) {
      case PathVerb::move: current = contour = element.points[0]; break;
      case PathVerb::line: current = element.points[0]; break;
      case PathVerb::cubic: current = element.points[2]; break;
      default: current = contour; break;
    }
  }
  return starts;
}

// Point and d/dt of element `index` at `t`.
std::pair<Point, Point> element_at(const CanonicalPath& path, const std::vector<Point>& starts,
                                   std::size_t index, double t) {
  const auto& element = path.elements[index];
  const Point p0 = starts[index];
  if (element.verb == PathVerb::line)
    return {{p0.x + (element.points[0].x - p0.x) * t, p0.y + (element.points[0].y - p0.y) * t},
            {element.points[0].x - p0.x, element.points[0].y - p0.y}};
  if (element.verb != PathVerb::cubic) return {element.points[0], {}};
  const auto [c1, c2, p3] = element.points;
  const double u = 1.0 - t;
  const auto blend = [&](double a, double b, double c, double d) {
    return u * u * u * a + 3.0 * u * u * t * b + 3.0 * u * t * t * c + t * t * t * d;
  };
  const auto slope = [&](double a, double b, double c, double d) {
    return 3.0 * (u * u * (b - a) + 2.0 * u * t * (c - b) + t * t * (d - c));
  };
  return {{blend(p0.x, c1.x, c2.x, p3.x), blend(p0.y, c1.y, c2.y, p3.y)},
          {slope(p0.x, c1.x, c2.x, p3.x), slope(p0.y, c1.y, c2.y, p3.y)}};
}

bool same_elements(const CanonicalPath& a, const CanonicalPath& b) noexcept {
  return a.elements.size() == b.elements.size() &&
      std::ranges::equal(a.elements, b.elements, {}, &PathElement::verb, &PathElement::verb);
}

}  // namespace

bool PrimitivePointFields::drives(std::string_view property) const noexcept {
  return std::ranges::find(properties, property) != properties.end();
}

void PrimitivePointFields::apply(PrimitiveIntent& intent, Point at) const {
  for (const auto& target : targets)
    set_primitive_field_value(intent, target.slot, value(target.slot.property, target.authored, at));
}

PrimitiveIntent point_scratch(const PrimitiveIntent& primitive) {
  auto scratch = primitive;
  scratch.field_assignments.clear();
  return scratch;
}

void update_point_field_bounds(CanonicalPath& path) {
  bool first = true;
  for (const auto& element : path.elements) {
    const std::size_t count = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::close ? 0 : 1;
    for (std::size_t index = 0; index < count; ++index) {
      const auto point = element.points[index];
      if (first) { path.bounds = {point.x, point.y, 0.0, 0.0}; first = false; continue; }
      const double right = std::max(path.bounds.x + path.bounds.width, point.x);
      const double bottom = std::max(path.bounds.y + path.bounds.height, point.y);
      path.bounds.x = std::min(path.bounds.x, point.x);
      path.bounds.y = std::min(path.bounds.y, point.y);
      path.bounds.width = right - path.bounds.x;
      path.bounds.height = bottom - path.bounds.y;
    }
  }
}

CanonicalPath per_point_elements(const PrimitiveIntent& primitive, const PrimitivePointFields& fields) {
  const auto rest = make_primitive_path(primitive);
  CanonicalPath path;
  path.fill_rule = rest.fill_rule;
  const auto starts = element_starts(rest);
  auto values = point_scratch(primitive);
  // Element `index` at `t` of the shape built with the values read at `read`.
  const auto mapped = [&](std::size_t index, double t, double read) -> std::optional<std::pair<Point, Point>> {
    fields.apply(values, element_at(rest, starts, index, read).first);
    const auto shape = make_primitive_path(values);
    if (!same_elements(shape, rest)) return std::nullopt;
    return element_at(shape, element_starts(shape), index, t);
  };
  const auto at = [&](std::size_t index, double t, int side) {
    auto result = mapped(index, t, t);
    if (!result) return element_at(rest, starts, index, t);
    if (side == 0) return *result;
    // Add how the read values change along the element, on `side` of t inside it.
    if (t + side * kPointFieldDifferenceStep > 1.0 || t + side * kPointFieldDifferenceStep < 0.0) side = -side;
    const double step = side * kPointFieldDifferenceStep;
    if (const auto ahead = mapped(index, t, t + step)) {
      result->second.x += (ahead->first.x - result->first.x) / step;
      result->second.y += (ahead->first.y - result->first.y) / step;
    }
    return *result;
  };
  // Smooth bends straight elements too; Fast keeps them straight and cubics unsplit.
  const int depth = fields.smooth ? kPointFieldMaxDepth : 0;
  for (std::size_t index = 0; index < rest.elements.size(); ++index) {
    const auto verb = rest.elements[index].verb;
    if (verb == PathVerb::cubic || (verb == PathVerb::line && fields.smooth)) {
      append_adaptive_hermite(path, [&](double t, int side) { return at(index, t, side); }, 0.0, 1.0, 1, std::nullopt, depth);
      continue;
    }
    switch (verb) {
      case PathVerb::move: case PathVerb::line: {
        const auto end = mapped(index, 1.0, 1.0);
        path.elements.push_back({verb, {{end ? end->first : rest.elements[index].points[0], {}, {}}}});
        break;
      }
      default: path.elements.push_back(rest.elements[index]); break;
    }
  }
  update_point_field_bounds(path);
  return path;
}

std::optional<CanonicalPath> make_point_field_primitive_path(const PrimitiveIntent& primitive,
                                                             const PrimitivePointFields& fields) {
  CanonicalPath path;
  const auto corner = [](const PrimitiveIntent& values, std::size_t) { return values.corner_radius; };
  switch (primitive.kind) {
  case PrimitiveKind::rectangle: return make_point_field_rectangle_path(primitive, fields);
  case PrimitiveKind::circle: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0) return path;
    append_point_field_curve(path, primitive, fields, [](const PrimitiveIntent& values, double angle) {
      const double rx = values.width * 0.5, ry = values.height * 0.5;
      const double cosine = std::cos(angle), sine = std::sin(angle);
      return std::pair{Point{rx * cosine, ry * sine}, Point{-rx * sine, ry * cosine}};
    }, -kPi / 2.0, kPi * 1.5, 4);
    path.elements.push_back({PathVerb::close, {}});
    break;
  }
  case PrimitiveKind::arc:
  case PrimitiveKind::pie: {
    const double sweep = std::clamp(primitive.sweep_angle, -360.0, 360.0);
    if (primitive.radius <= 0.0 || sweep == 0.0) return path;
    const bool wedge = primitive.kind == PrimitiveKind::pie && std::abs(sweep) < 360.0;
    if (wedge) path.elements.push_back({PathVerb::move, {{{}, {}, {}}}});
    append_point_field_curve(path, primitive, fields, [](const PrimitiveIntent& values, double t) {
      const double turn = std::clamp(values.sweep_angle, -360.0, 360.0) * kPi / 180.0;
      const double angle = values.start_angle * kPi / 180.0 + turn * t;
      const double cosine = std::cos(angle), sine = std::sin(angle);
      return std::pair{Point{values.radius * cosine, values.radius * sine},
                       Point{-values.radius * sine * turn, values.radius * cosine * turn}};
    }, 0.0, 1.0, static_cast<std::uint32_t>(std::max(1.0, std::ceil(std::abs(sweep) / 90.0))),
        wedge ? PathVerb::line : PathVerb::move);
    if (primitive.kind == PrimitiveKind::pie) path.elements.push_back({PathVerb::close, {}});
    break;
  }
  case PrimitiveKind::donut: {
    path.fill_rule = FillRule::even_odd;
    if (primitive.radius <= 0.0 || primitive.inner_radius <= 0.0 || primitive.inner_radius >= primitive.radius)
      return path;
    append_point_field_circle(path, primitive, fields, [](const PrimitiveIntent& values) { return values.radius; }, 2.0 * kPi);
    append_point_field_circle(path, primitive, fields,
                              [](const PrimitiveIntent& values) { return values.inner_radius; }, -2.0 * kPi);
    break;
  }
  case PrimitiveKind::polygon: {
    const auto count = std::min<std::uint32_t>(primitive.point_count, 1024);
    if (count < 3 || primitive.radius <= 0.0) return path;
    std::vector<Point> rest;
    for (std::uint32_t index = 0; index < count; ++index) rest.push_back(polar(primitive.radius, -90.0 + 360.0 * index / count));
    path = per_point_polyline(primitive, fields, rest, [count](const PrimitiveIntent& values, std::size_t index) {
      return polar(values.radius, -90.0 + 360.0 * static_cast<double>(index) / count);
    }, corner);
    break;
  }
  case PrimitiveKind::star: {
    const auto count = std::min<std::uint32_t>(primitive.point_count, 1024);
    if (count < 2 || primitive.radius <= 0.0 || primitive.inner_radius <= 0.0) return path;
    const auto vertex = [count](const PrimitiveIntent& values, std::size_t index) {
      return polar(index % 2 == 0 ? values.radius : values.inner_radius, -90.0 + 180.0 * static_cast<double>(index) / count);
    };
    std::vector<Point> rest;
    for (std::uint32_t index = 0; index < count * 2; ++index) rest.push_back(vertex(primitive, index));
    path = per_point_polyline(primitive, fields, rest, vertex, [](const PrimitiveIntent& values, std::size_t index) {
      return index % 2 == 0 ? values.corner_radius : values.inner_corner_radius;
    });
    break;
  }
  case PrimitiveKind::gear: {
    const auto teeth = std::min<std::uint32_t>(primitive.point_count, 1024);
    if (teeth < 3 || primitive.radius <= 0.0 || primitive.inner_radius <= 0.0 || primitive.inner_radius >= primitive.radius)
      return path;
    const auto vertex = [teeth](const PrimitiveIntent& values, std::size_t index) {
      const bool tip = index % 4 == 1 || index % 4 == 2;
      return polar(tip ? values.radius : values.inner_radius, -90.0 + 90.0 * static_cast<double>(index) / teeth);
    };
    std::vector<Point> rest;
    for (std::uint32_t index = 0; index < teeth * 4; ++index) rest.push_back(vertex(primitive, index));
    path = per_point_polyline(primitive, fields, rest, vertex, corner);
    if (primitive.hole_radius > 0.0 && primitive.hole_radius < primitive.inner_radius) {
      path.fill_rule = FillRule::even_odd;
      append_point_field_circle(path, primitive, fields,
                                [](const PrimitiveIntent& values) { return values.hole_radius; }, -2.0 * kPi);
    }
    break;
  }
  case PrimitiveKind::arrow:
  case PrimitiveKind::cross:
  case PrimitiveKind::trapezoid:
  case PrimitiveKind::parallelogram:
  case PrimitiveKind::speech_bubble:
  case PrimitiveKind::tetromino: {
    const auto rest = primitive_outline_vertices(primitive);
    if (rest.empty()) return path;
    path = per_point_polyline(primitive, fields, rest, [&rest](const PrimitiveIntent& values, std::size_t index) {
      const auto vertices = primitive_outline_vertices(values);
      return vertices.size() == rest.size() ? vertices[index] : rest[index];
    }, primitive_outline_radius);
    break;
  }
  case PrimitiveKind::line: {
    if (primitive.width <= 0.0) return path;
    auto values = point_scratch(primitive);
    for (const double side : {-1.0, 1.0}) {
      fields.apply(values, {side * primitive.width * 0.5, 0.0});
      path.elements.push_back({side < 0 ? PathVerb::move : PathVerb::line, {{{side * values.width * 0.5, 0.0}, {}, {}}}});
    }
    break;
  }
  case PrimitiveKind::spiral: {
    const double sweep = std::clamp(primitive.sweep_angle, -7200.0, 7200.0);
    if (primitive.radius <= 0.0 || primitive.inner_radius < 0.0 || sweep == 0.0) return path;
    const auto segments = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(std::abs(sweep) / 10.0)), 8, 2048);
    append_point_field_curve(path, primitive, fields, [](const PrimitiveIntent& values, double t) {
      const double turn = std::clamp(values.sweep_angle, -7200.0, 7200.0) * kPi / 180.0;
      const double growth = values.radius - values.inner_radius;
      const double radius = values.inner_radius + growth * t;
      const double angle = -kPi / 2.0 + turn * t, cosine = std::cos(angle), sine = std::sin(angle);
      return std::pair{Point{radius * cosine, radius * sine},
                       Point{growth * cosine - radius * turn * sine, growth * sine + radius * turn * cosine}};
    }, 0.0, 1.0, static_cast<std::uint32_t>(segments));
    break;
  }
  case PrimitiveKind::capsule:
  case PrimitiveKind::heart:
  case PrimitiveKind::teardrop:
  case PrimitiveKind::cloud: return per_point_elements(primitive, fields);
  case PrimitiveKind::rose: return make_rose_path(primitive, &fields);
  case PrimitiveKind::maurer_rose: return make_maurer_rose_path(primitive, &fields);
  case PrimitiveKind::lissajous: return make_lissajous_path(primitive, &fields);
  case PrimitiveKind::fractal_curve: return make_fractal_curve_path(primitive, &fields);
  case PrimitiveKind::hypocycloid: return make_hypocycloid_path(primitive, &fields);
  case PrimitiveKind::grid: {
    if (primitive.width <= 0.0 || primitive.height <= 0.0 ||
        (!primitive.grid_vertical_lines && !primitive.grid_horizontal_lines)) return path;
    auto values = point_scratch(primitive);
    std::uint32_t line{};
    // Points along a line read the frame there; its variation reads at its center
    // and carries the whole line, as it carries a straight one.
    const auto append = [&](std::uint32_t index, std::uint32_t segments, bool vertical) {
      const double along = static_cast<double>(index) / segments - 0.5;
      const auto at = [&](const PrimitiveIntent& read, double s) {
        return vertical ? Point{read.width * along, read.height * (s - 0.5)} : Point{read.width * (s - 0.5), read.height * along};
      };
      const auto read = [&](double s) -> const PrimitiveIntent& { fields.apply(values, at(primitive, s)); return values; };
      const auto start = at(read(0.0), 0.0);
      const auto finish = at(read(1.0), 1.0);
      const auto controls = grid_line_controls(read(0.5), line, start, finish);
      path.elements.push_back({PathVerb::move, {{controls[0], {}, {}}}});
      if (!fields.smooth) {
        path.elements.push_back({PathVerb::line, {{controls[1], {}, {}}}});
        return;
      }
      // The variation as a similarity: start -> controls[0], finish -> controls[1].
      const Point chord{finish.x - start.x, finish.y - start.y}, moved{controls[1].x - controls[0].x, controls[1].y - controls[0].y};
      const double length = chord.x * chord.x + chord.y * chord.y;
      const Point turn = length > 1e-24 ? Point{(moved.x * chord.x + moved.y * chord.y) / length,
                                                (moved.y * chord.x - moved.x * chord.y) / length} : Point{1.0, 0.0};
      const auto carry = [&](Point d) { return Point{turn.x * d.x - turn.y * d.y, turn.x * d.y + turn.y * d.x}; };
      const auto piece = [&](double s, double read_s) {
        const auto& values_at = read(read_s);
        const auto offset = carry({at(values_at, s).x - start.x, at(values_at, s).y - start.y});
        return std::pair{Point{controls[0].x + offset.x, controls[0].y + offset.y},
                         carry(vertical ? Point{0.0, values_at.height} : Point{values_at.width, 0.0})};
      };
      append_adaptive_hermite(path, [&](double s, int side) {
        return with_value_change(piece, s, side, kPointFieldDifferenceStep, 0.0, 1.0);
      }, 0.0, 1.0, 1, std::nullopt);
    };
    for (std::uint32_t column = 0; column <= primitive.grid_x_segments; ++column, ++line)
      if (primitive.grid_vertical_lines && primitive.grid_x_segments) append(column, primitive.grid_x_segments, true);
    for (std::uint32_t row = 0; row <= primitive.grid_y_segments; ++row, ++line)
      if (primitive.grid_horizontal_lines && primitive.grid_y_segments) append(row, primitive.grid_y_segments, false);
    break;
  }
  default: return std::nullopt;
  }
  update_point_field_bounds(path);
  return path;
}

CanonicalPath make_point_field_rectangle_path(const PrimitiveIntent& rectangle, const PrimitivePointFields& points) {
  // Clockwise from top-right, like the rounded rectangle; each point reads its own values.
  struct Values final { double width, height, radius; };
  const auto read = [&](Point at) {
    const auto value = [&](std::string_view property, double authored) {
      return points.drives(property) ? std::clamp(points.value(property, authored, at), 0.0, 1e6) : authored;
    };
    return Values{value(kPrimitiveWidth, rectangle.width), value(kPrimitiveHeight, rectangle.height),
                  value(kPrimitiveCornerRadius, rectangle.corner_radius)};
  };
  constexpr std::array<Point, 4> sides{{{1, -1}, {1, 1}, {-1, 1}, {-1, -1}}};
  const auto vertex = [&](const Values& values, std::size_t index) {
    return Point{sides[index].x * values.width * 0.5, sides[index].y * values.height * 0.5};
  };
  const auto radius = [](const Values& values, std::size_t) { return values.radius; };
  const Values authored{rectangle.width, rectangle.height, rectangle.corner_radius};
  std::vector<Point> rest;
  for (std::size_t index = 0; index < sides.size(); ++index) rest.push_back(vertex(authored, index));
  CanonicalPath path;
  if (points.smooth) {
    Values current{};
    path = smooth_point_polyline(rest, std::vector<double>(4, rectangle.corner_radius), true,
        rectangle.corner_radius > 0.0 || points.drives(kPrimitiveCornerRadius),
        [&](Point at) -> const Values& { current = read(at); return current; }, vertex, radius);
  } else {
    std::vector<Point> vertices;
    std::vector<double> radii;
    for (std::size_t index = 0; index < rest.size(); ++index) {
      const auto values = read(rest[index]);
      vertices.push_back(vertex(values, index));
      radii.push_back(values.radius);
    }
    path = make_rounded_polyline(vertices, radii);
  }
  update_point_field_bounds(path);
  return path;
}

}  // namespace vecto::core
