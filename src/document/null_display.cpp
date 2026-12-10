#include "vecto/core/null_display.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace vecto::core {
namespace {

constexpr double kTau = 2 * std::numbers::pi;

std::vector<Point> ellipse(double cx, double cy, double r, int segments = 48) {
  std::vector<Point> points;
  points.reserve(std::size_t(segments));
  for (int i = 0; i < segments; ++i) {
    const double a = kTau * i / segments;
    points.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
  }
  return points;
}

std::vector<Point> regular(int sides, double start) {
  std::vector<Point> points;
  for (int i = 0; i < sides; ++i) {
    const double a = start + kTau * i / sides;
    points.push_back({std::cos(a), std::sin(a)});
  }
  return points;
}

// Seven-segment glyphs: segments a b c d e f g as bits 0..6.
constexpr std::array<std::uint8_t, 10> kDigitSegments{0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

// Appends the segment strokes of `text`, one unit high, centered on the origin.
void append_digits(std::vector<NullShapeContour>& out, std::string_view text) {
  constexpr double kWidth = 0.5, kGap = 0.25, kDot = 0.2;
  double total = 0;
  for (const char c : text) total += (c == '.' ? kDot : kWidth) + kGap;
  total -= kGap;
  double x = -total / 2;
  const auto line = [&](double x0, double y0, double x1, double y1) {
    out.push_back({{{x0, y0}, {x1, y1}}, false, false, false});
  };
  for (const char c : text) {
    if (c == '.') {
      line(x + kDot / 2, 0.42, x + kDot / 2, 0.5);
      x += kDot + kGap;
      continue;
    }
    const double l = x, r = x + kWidth, t = -0.5, m = 0, b = 0.5;
    const std::uint8_t segments = c == '-' ? 0x40 : c >= '0' && c <= '9' ? kDigitSegments[std::size_t(c - '0')] : 0;
    if (segments & 0x01) line(l, t, r, t);
    if (segments & 0x02) line(r, t, r, m);
    if (segments & 0x04) line(r, m, r, b);
    if (segments & 0x08) line(l, b, r, b);
    if (segments & 0x10) line(l, m, l, b);
    if (segments & 0x20) line(l, t, l, m);
    if (segments & 0x40) line(l, m, r, m);
    x += kWidth + kGap;
  }
}

// Unit outlines in [-1, 1] (y down); the Numeric shape is one unit high.
std::vector<NullShapeContour> unit_contours(const NullDisplayIntent& display, double value) {
  std::vector<NullShapeContour> out;
  const auto closed = [&](std::vector<Point> points) { out.push_back({std::move(points), true, display.fill, false}); };
  const auto open = [&](std::vector<Point> points) { out.push_back({std::move(points), false, false, false}); };
  switch (display.shape) {
    case NullShape::none: break;
    case NullShape::point: out.push_back({ellipse(0, 0, 0.25, 24), true, true, true}); break;
    case NullShape::cross: open({{-1, 0}, {1, 0}}); open({{0, -1}, {0, 1}}); break;
    case NullShape::crosshair:
      closed(ellipse(0, 0, 0.7));
      open({{-1, 0}, {-0.35, 0}}); open({{0.35, 0}, {1, 0}});
      open({{0, -1}, {0, -0.35}}); open({{0, 0.35}, {0, 1}});
      break;
    case NullShape::circle: closed(ellipse(0, 0, 1)); break;
    case NullShape::square: closed({{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}); break;
    case NullShape::diamond: closed({{0, -1}, {1, 0}, {0, 1}, {-1, 0}}); break;
    case NullShape::triangle: closed(regular(3, -std::numbers::pi / 2)); break;
    case NullShape::hexagon: closed(regular(6, 0)); break;
    case NullShape::star: {
      std::vector<Point> points;
      for (int i = 0; i < 10; ++i) {
        const double a = -std::numbers::pi / 2 + kTau * i / 10, r = i % 2 ? 0.45 : 1.0;
        points.push_back({r * std::cos(a), r * std::sin(a)});
      }
      closed(std::move(points));
      break;
    }
    case NullShape::arrow:
      closed({{-1, -0.18}, {0.2, -0.18}, {0.2, -0.5}, {1, 0}, {0.2, 0.5}, {0.2, 0.18}, {-1, 0.18}});
      break;
    case NullShape::double_arrow:
      closed({{-1, 0}, {-0.45, -0.5}, {-0.45, -0.18}, {0.45, -0.18}, {0.45, -0.5}, {1, 0},
              {0.45, 0.5}, {0.45, 0.18}, {-0.45, 0.18}, {-0.45, 0.5}});
      break;
    case NullShape::four_arrows: {
      constexpr double w = 0.12;
      constexpr std::array<Point, 6> arm{{{w, -w}, {0.55, -w}, {0.55, -0.3}, {1, 0}, {0.55, 0.3}, {0.55, w}}};
      std::vector<Point> points;
      for (int k = 0; k < 4; ++k)
        for (auto p : arm) {
          for (int turn = 0; turn < k; ++turn) p = {-p.y, p.x};
          points.push_back(p);
        }
      closed(std::move(points));
      break;
    }
    case NullShape::rotate_arrow: {
      // A 260° arc with an arrowhead at its end, turning clockwise on screen.
      std::vector<Point> arc;
      constexpr int kSteps = 40;
      const double start = std::numbers::pi * 0.65, sweep = std::numbers::pi * 260 / 180;
      for (int i = 0; i <= kSteps; ++i) {
        const double a = start + sweep * i / kSteps;
        arc.push_back({std::cos(a), std::sin(a)});
      }
      const auto tip = arc.back();
      const double end = start + sweep;
      const Point tangent{-std::sin(end), std::cos(end)}, radial{std::cos(end), std::sin(end)};
      open(std::move(arc));
      open({{tip.x - tangent.x * 0.35 + radial.x * 0.25, tip.y - tangent.y * 0.35 + radial.y * 0.25}, tip,
            {tip.x - tangent.x * 0.35 - radial.x * 0.25, tip.y - tangent.y * 0.35 - radial.y * 0.25}});
      break;
    }
    case NullShape::eye: {
      std::vector<Point> lids;
      constexpr int kSteps = 24;
      for (int i = 0; i <= kSteps; ++i) {
        const double x = -1 + 2.0 * i / kSteps;
        lids.push_back({x, -0.6 * (1 - x * x)});
      }
      for (int i = kSteps - 1; i > 0; --i) {
        const double x = -1 + 2.0 * i / kSteps;
        lids.push_back({x, 0.6 * (1 - x * x)});
      }
      closed(std::move(lids));
      out.push_back({ellipse(0, 0, 0.3, 32), true, true, true});
      break;
    }
    case NullShape::pin:
      open({{0, 0}, {0, -0.5}});
      closed(ellipse(0, -0.75, 0.25, 32));
      break;
    case NullShape::numeric: append_digits(out, null_numeric_text(display, value)); break;
    // The handle is added in Null space, so a stretched frame keeps it round.
    case NullShape::slider: closed({{-1, -0.25}, {1, -0.25}, {1, 0.25}, {-1, 0.25}}); break;
    case NullShape::region: closed({{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}); break;
  }
  return out;
}

}  // namespace

std::string null_numeric_text(const NullDisplayIntent& display, double value) {
  if (!std::isfinite(value)) return "-";
  const int decimals = std::clamp(int(std::lround(display.decimals)), 0, 4);
  const double scale = std::pow(10.0, decimals);
  double rounded = std::round(value * scale) / scale;
  if (rounded == 0) rounded = 0;  // never "-0"
  char text[64];
  std::snprintf(text, sizeof text, "%.*f", decimals, std::clamp(rounded, -1e12, 1e12));
  return text;
}

namespace {
// Unit shape space to Null space: Numeric digits are one unit high; the other
// outlines span [-1, 1].
struct ShapeFrame final {
  double sx, sy, c, s;
  Point center;
  ShapeFrame(const NullDisplayIntent& display, Point origin) : center(origin) {
    const double half = display.shape == NullShape::numeric ? display.size : display.size / 2;
    sx = half * display.aspect; sy = half;
    const double radians = display.rotation * std::numbers::pi / 180;
    c = std::cos(radians); s = std::sin(radians);
  }
  [[nodiscard]] Point to_null(Point p) const {
    const double x = p.x * sx, y = p.y * sy;
    return {center.x + x * c - y * s, center.y + x * s + y * c};
  }
  [[nodiscard]] Point to_unit(Point p) const {
    const double x = p.x - center.x, y = p.y - center.y;
    return {sx > 0 ? (x * c + y * s) / sx : 0, sy > 0 ? (-x * s + y * c) / sy : 0};
  }
};
// A value's place in its range as -1..1 (0 for an empty range).
double unit_of(double value, double minimum, double maximum) {
  return maximum == minimum ? 0 : std::clamp((value - minimum) / (maximum - minimum), 0.0, 1.0) * 2 - 1;
}
double value_of(double unit, double minimum, double maximum, double step) {
  double value = minimum + (std::clamp(unit, -1.0, 1.0) + 1) / 2 * (maximum - minimum);
  if (step > 0) value = minimum + std::round((value - minimum) / step) * step;
  return std::clamp(value, std::min(minimum, maximum), std::max(minimum, maximum));
}
}  // namespace

double null_control_value(const NullDisplayIntent& display, bool y) noexcept {
  const double value = y ? display.control_y : display.control_x;
  const double minimum = y ? display.minimum_y : display.minimum_x, maximum = y ? display.maximum_y : display.maximum_x;
  return std::clamp(value, std::min(minimum, maximum), std::max(minimum, maximum));
}

Point null_control_handle(const NullDisplayIntent& display, Point center) noexcept {
  const ShapeFrame frame(display, center);
  const double x = unit_of(display.control_x, display.minimum_x, display.maximum_x);
  // A region's Y grows upward; the canvas grows downward.
  const double y = display.shape == NullShape::region ? -unit_of(display.control_y, display.minimum_y, display.maximum_y) : 0;
  return frame.to_null({x, y});
}

double null_control_handle_radius(const NullDisplayIntent& display) noexcept {
  return display.size / 2 * (display.shape == NullShape::slider ? 0.35 : 0.12);
}

std::array<double, 2> null_control_values_at(const NullDisplayIntent& display, Point center, Point handle) noexcept {
  const auto unit = ShapeFrame(display, center).to_unit(handle);
  return {value_of(unit.x, display.minimum_x, display.maximum_x, display.step),
          display.shape == NullShape::region ? value_of(-unit.y, display.minimum_y, display.maximum_y, display.step)
                                             : display.control_y};
}

std::vector<NullShapeContour> null_shape_contours(const NullDisplayIntent& display, Point center, double value) {
  auto contours = unit_contours(display, value);
  const ShapeFrame frame(display, center);
  for (auto& contour : contours)
    for (auto& p : contour.points) p = frame.to_null(p);
  if (null_control_shape(display.shape)) {
    const auto handle = null_control_handle(display, center);
    contours.push_back({ellipse(handle.x, handle.y, null_control_handle_radius(display), 24), true, true, true});
  }
  return contours;
}

bool plain_null(const GroupIntent& g) noexcept {
  return !g.particles_3d && !g.selection_object && !g.dimension && !g.layout && !g.filter_layer && !g.recording && !g.perspective && !g.pattern && !g.editorial &&
         !g.composition && !g.camera && !g.alembic && !g.alembic_proxy && !g.gltf_proxy && !g.drawing_sheet && !g.bone;
}

const NullDisplayIntent* null_display_of(const Document& document, const Uuid& id) noexcept {
  const auto* group = document.find_group(id);
  return group && plain_null(*group) ? &group->null_display : nullptr;
}

NullDisplayIntent* mutable_null_display_of(Document& document, const Uuid& id) {
  if (!null_display_of(document, id)) return nullptr;
  return &document.mutable_find<GroupIntent>(id)->null_display;
}

std::optional<double> null_display_value(const Document& document, const Uuid& id) noexcept {
  const auto* display = null_display_of(document, id);
  const auto* transform = document.transform_of(id);
  if (!display || !transform) return std::nullopt;
  switch (display->value) {
    case NullValue::position_x: return transform->position.x;
    case NullValue::position_y: return transform->position.y;
    case NullValue::rotation: return transform->rotation;
    case NullValue::scale_x: return transform->scale.x * 100;
    case NullValue::scale_y: return transform->scale.y * 100;
  }
  return std::nullopt;
}

}  // namespace vecto::core
