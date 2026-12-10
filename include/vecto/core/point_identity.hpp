#pragma once

#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {

struct SemanticPoint final {
  std::uint32_t point_id{};
  Point position{};
};

std::vector<SemanticPoint> cloud_semantic_points(const PrimitiveIntent&);
std::vector<SemanticPoint> grid_semantic_points(const PrimitiveIntent&);

// Source control topology, before rounded-corner construction or renderer
// tessellation. The ordinal names a semantic control in the primitive definition.
// It is never used to match evaluated storage slots across sources.
inline std::vector<SemanticPoint> primitive_semantic_points(const PrimitiveIntent& source) {
  std::vector<SemanticPoint> result;
  const auto append = [&](Point position) {
    result.push_back({static_cast<std::uint32_t>(result.size() + 1), position});
  };
  const auto polar = [](double radius, double degrees) {
    const double angle = degrees * std::numbers::pi / 180.0;
    return Point{radius * std::cos(angle), radius * std::sin(angle)};
  };
  const auto vertices = [&](std::initializer_list<Point> points) {
    for (const auto point : points) append(point);
  };
  const double x = source.width * .5, y = source.height * .5;
  switch (source.kind) {
    case PrimitiveKind::tetromino:
    case PrimitiveKind::rose:
    case PrimitiveKind::maurer_rose:
    case PrimitiveKind::lissajous:
    case PrimitiveKind::hypocycloid:
    case PrimitiveKind::fractal_curve:
    case PrimitiveKind::pattern_grid:
    case PrimitiveKind::qr_code:
    case PrimitiveKind::barcode:
    case PrimitiveKind::background:
    case PrimitiveKind::material:
    case PrimitiveKind::parametric_3d:
      break;
    case PrimitiveKind::circle:
      vertices({{0, -y}, {x, 0}, {0, y}, {-x, 0}});
      break;
    case PrimitiveKind::donut:
      for (double angle : {-90.0, 0.0, 90.0, 180.0}) append(polar(source.radius, angle));
      if (source.kind == PrimitiveKind::donut)
        for (double angle : {-90.0, 0.0, 90.0, 180.0}) append(polar(source.inner_radius, angle));
      return result;
    case PrimitiveKind::arc:
    case PrimitiveKind::pie:
      append(polar(source.radius, source.start_angle));
      append(polar(source.radius, source.start_angle + std::clamp(source.sweep_angle, -360.0, 360.0)));
      if (source.kind == PrimitiveKind::pie) append({});
      return result;
    case PrimitiveKind::polygon:
    case PrimitiveKind::star: {
      const auto count = std::min(source.point_count, 1024U) * (source.kind == PrimitiveKind::star ? 2U : 1U);
      for (std::uint32_t i = 0; i < count; ++i)
        append(polar(source.kind == PrimitiveKind::star && i % 2 ? source.inner_radius : source.radius,
                     -90.0 + 360.0 * i / count));
      return result;
    }
    case PrimitiveKind::spiral:
      append(polar(source.inner_radius, -90));
      append(polar(source.radius, -90 + std::clamp(source.sweep_angle, -7200.0, 7200.0)));
      break;
    case PrimitiveKind::cloud: return cloud_semantic_points(source);
    case PrimitiveKind::grid: return grid_semantic_points(source);
    case PrimitiveKind::line: vertices({{-x, 0}, {x, 0}}); break;
    case PrimitiveKind::rectangle:
    case PrimitiveKind::capsule:
      vertices({{-x, -y}, {x, -y}, {x, y}, {-x, y}}); break;
    case PrimitiveKind::arrow: {
      const auto shaft = std::clamp(source.thickness, 0.0, source.height) * .5;
      const auto head = std::clamp(source.head_length, 0.0, source.double_sided ? x : source.width);
      const auto right = x - head, left = -x + head;
      if (source.double_sided)
        vertices({{-x, 0}, {left, -y}, {left, -shaft}, {right, -shaft}, {right, -y},
                  {x, 0}, {right, y}, {right, shaft}, {left, shaft}, {left, y}});
      else vertices({{-x, -shaft}, {right, -shaft}, {right, -y}, {x, 0},
                     {right, y}, {right, shaft}, {-x, shaft}});
      break;
    }
    case PrimitiveKind::cross: {
      const auto ax = std::min(x, source.thickness * .5), ay = std::min(y, source.thickness * .5);
      vertices({{-ax, -y}, {ax, -y}, {ax, -ay}, {x, -ay}, {x, ay}, {ax, ay},
                {ax, y}, {-ax, y}, {-ax, ay}, {-x, ay}, {-x, -ay}, {-ax, -ay}});
      break;
    }
    case PrimitiveKind::gear: {
      const auto teeth = std::min(source.point_count, 1024U);
      for (std::uint32_t i = 0; i < teeth * 4; ++i)
        append(polar(i % 4 == 1 || i % 4 == 2 ? source.radius : source.inner_radius,
                     -90.0 + 90.0 * i / teeth));
      if (source.hole_radius > 0 && source.hole_radius < source.inner_radius)
        for (std::uint32_t i = 0; i < 4; ++i)
          result.push_back({4097U + i, polar(source.hole_radius, -90.0 - 90.0 * i)});
      break;
    }
    case PrimitiveKind::trapezoid: {
      const auto top = std::clamp(source.top_width, 0.0, source.width) * .5;
      vertices({{-top, -y}, {top, -y}, {x, y}, {-x, y}}); break;
    }
    case PrimitiveKind::parallelogram: {
      const auto shift = std::clamp(source.skew, -source.width, source.width) * .5;
      vertices({{-x + shift, -y}, {x + shift, -y}, {x - shift, y}, {-x - shift, y}}); break;
    }
    case PrimitiveKind::speech_bubble: {
      const auto tail = std::clamp(source.top_width, 0.0, source.width) * .5;
      const auto offset = std::clamp(source.skew, -x + tail, x - tail);
      vertices({{-x, -y}, {x, -y}, {x, y}, {offset + tail, y},
                {std::clamp(source.start_angle, -source.width * 2, source.width * 2),
                 y + std::clamp(source.head_length, 0.0, source.height * 3)},
                {offset - tail, y}, {-x, y}}); break;
    }
    case PrimitiveKind::heart:
      vertices({{0, y}, {-x, -y * .15},
                {0, -y + std::clamp(source.inner_radius, 0.0, source.height * .45)},
                {x, -y * .15}}); break;
    case PrimitiveKind::teardrop:
      vertices({{std::clamp(source.skew, -x, x), -y}, {-x, y * .35}, {0, y}, {x, y * .35}}); break;
    case PrimitiveKind::crescent:
      // The two source circles retain their cardinal controls across changes to
      // their evaluated intersection topology.
      for (double angle : {-90.0, 0.0, 90.0, 180.0}) append(polar(source.radius, angle));
      for (double angle : {-90.0, 0.0, 90.0, 180.0}) {
        auto point = polar(source.inner_radius, angle); point.x += source.skew; append(point);
      }
      break;
  }
  return result;
}

}  // namespace vecto::core
