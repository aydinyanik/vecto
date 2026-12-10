#include "transform_box.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
namespace {

constexpr double kPositionLimit = 1.e6;
constexpr double kRotationLimit = 3600.;
constexpr double kScaleLimit = 100.;
// A collapsed axis cannot be inverted again; keep its sign so the artwork can flip through it.
constexpr double kMinimumScale = 1.e-4;

double effective_scale_y(const TransformBoxValues& values) noexcept {
  return values.uniform_scale ? values.scale_x : values.scale_y;
}

core::Point pivot_point(const TransformBox& box) noexcept {
  return {box.pivot_origin.x + box.values.pivot_x, box.pivot_origin.y + box.values.pivot_y};
}

// The linear part R(rotation) * S(scale x, scale y).
core::AffineTransform linear(double rotation, double scale_x, double scale_y) noexcept {
  const double angle = rotation * std::numbers::pi / 180.;
  const double cosine = std::cos(angle), sine = std::sin(angle);
  return {cosine * scale_x, sine * scale_x, -sine * scale_y, cosine * scale_y, 0., 0.};
}

core::Point apply(const core::AffineTransform& m, core::Point v) noexcept {
  return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y};
}

// A resize handle's point on the incoming bounds, in the box handle order.
core::Point handle_point(const core::Rect& bounds, std::size_t index) noexcept {
  const double left = bounds.x, right = bounds.x + bounds.width;
  const double top = bounds.y, bottom = bounds.y + bounds.height;
  const double middle_x = bounds.x + bounds.width * .5, middle_y = bounds.y + bounds.height * .5;
  const std::array<core::Point, 8> points{{{left, top}, {middle_x, top}, {right, top}, {right, middle_y},
                                           {right, bottom}, {middle_x, bottom}, {left, bottom}, {left, middle_y}}};
  return points[index % 8];
}

double clamped_scale(double value) noexcept {
  if (!std::isfinite(value)) return 1.;
  if (std::abs(value) < kMinimumScale) value = std::copysign(kMinimumScale, value);
  return std::clamp(value, -kScaleLimit, kScaleLimit);
}

double clamped_position(double value) noexcept {
  return std::clamp(value, -kPositionLimit, kPositionLimit);
}

TransformBoxValues resized(const TransformBox& start, std::size_t index, core::Point delta, bool proportional) noexcept {
  auto result = start.values;
  const double scale_x = start.values.scale_x, scale_y = effective_scale_y(start.values);
  const auto start_linear = linear(start.values.rotation, scale_x, scale_y);
  const auto handle = handle_point(start.bounds, index);
  const auto anchor = handle_point(start.bounds, index + 4);
  const auto map = transform_box_matrix(start);
  const auto moved_anchor = core::transform_point(map, anchor);
  const auto moved_handle = core::transform_point(map, handle);
  const core::Point target{moved_handle.x + delta.x, moved_handle.y + delta.y};
  // The target in the box's own turned axes, where each component is a scale times the extent.
  const auto unturn = linear(-start.values.rotation, 1., 1.);
  const auto local = apply(unturn, {target.x - moved_anchor.x, target.y - moved_anchor.y});
  const core::Point extent{handle.x - anchor.x, handle.y - anchor.y};
  const bool corner = index % 2 == 0;
  const bool horizontal = index != 1 && index != 5;
  const bool vertical = index != 3 && index != 7;
  double next_x = scale_x, next_y = scale_y;
  if (horizontal && std::abs(extent.x) > 1.e-12) next_x = local.x / extent.x;
  if (vertical && std::abs(extent.y) > 1.e-12) next_y = local.y / extent.y;
  if (start.values.uniform_scale || proportional) {
    double factor = 1.;
    if (corner) {
      const core::Point scaled{scale_x * extent.x, scale_y * extent.y};
      const double length = scaled.x * scaled.x + scaled.y * scaled.y;
      if (length > 1.e-24) factor = (local.x * scaled.x + local.y * scaled.y) / length;
    } else if (horizontal && std::abs(scale_x) > 1.e-12) {
      factor = next_x / scale_x;
    } else if (vertical && std::abs(scale_y) > 1.e-12) {
      factor = next_y / scale_y;
    }
    next_x = scale_x * factor;
    next_y = scale_y * factor;
  }
  result.scale_x = clamped_scale(next_x);
  if (!start.values.uniform_scale) result.scale_y = clamped_scale(next_y);
  // Keep the anchor where it is: the scale changes about the pivot, so Position compensates.
  const auto next_linear = linear(result.rotation, result.scale_x, effective_scale_y(result));
  const auto pivot = pivot_point(start);
  const core::Point arm{anchor.x - pivot.x, anchor.y - pivot.y};
  const auto before = apply(start_linear, arm), after = apply(next_linear, arm);
  result.position_x = clamped_position(start.values.position_x + before.x - after.x);
  result.position_y = clamped_position(start.values.position_y + before.y - after.y);
  return result;
}

// Moves the pivot by `offset` (incoming artwork units) and keeps the transformed artwork in place.
TransformBoxValues moved_pivot(const TransformBox& start, core::Point offset) noexcept {
  auto result = start.values;
  const auto m = linear(start.values.rotation, start.values.scale_x, effective_scale_y(start.values));
  const auto mapped = apply(m, offset);
  result.pivot_x = clamped_position(start.values.pivot_x + offset.x);
  result.pivot_y = clamped_position(start.values.pivot_y + offset.y);
  result.position_x = clamped_position(start.values.position_x + mapped.x - offset.x);
  result.position_y = clamped_position(start.values.position_y + mapped.y - offset.y);
  return result;
}

}  // namespace

core::AffineTransform transform_box_matrix(const TransformBox& box) noexcept {
  auto m = linear(box.values.rotation, box.values.scale_x, effective_scale_y(box.values));
  const auto pivot = pivot_point(box);
  const auto turned = apply(m, pivot);
  m.tx = pivot.x + box.values.position_x - turned.x;
  m.ty = pivot.y + box.values.position_y - turned.y;
  return m;
}

std::array<core::Point, 4> transform_box_quad(const TransformBox& box) noexcept {
  const auto m = transform_box_matrix(box);
  const auto& b = box.bounds;
  return {core::transform_point(m, {b.x, b.y}), core::transform_point(m, {b.x + b.width, b.y}),
          core::transform_point(m, {b.x + b.width, b.y + b.height}), core::transform_point(m, {b.x, b.y + b.height})};
}

core::Point transform_box_pivot(const TransformBox& box) noexcept {
  const auto pivot = pivot_point(box);
  return {pivot.x + box.values.position_x, pivot.y + box.values.position_y};
}

TransformBoxValues transform_box_drag(const TransformBox& start, TransformBoxPart part,
    core::Point start_pointer, core::Point pointer, double rotation_delta, bool proportional) noexcept {
  const core::Point delta{pointer.x - start_pointer.x, pointer.y - start_pointer.y};
  auto result = start.values;
  if (transform_box_resizes(part)) return resized(start, static_cast<std::size_t>(part), delta, proportional);
  if (part == TransformBoxPart::rotate) {
    result.rotation = std::clamp(start.values.rotation + rotation_delta, -kRotationLimit, kRotationLimit);
  } else if (part == TransformBoxPart::pivot) {
    // The pointer moves the pivot on the transformed artwork; read it back in incoming units.
    const auto m = linear(start.values.rotation, start.values.scale_x, effective_scale_y(start.values));
    const auto inverse = core::inverse(m);
    if (!inverse) return result;
    return moved_pivot(start, apply(*inverse, delta));
  } else {
    result.position_x = clamped_position(start.values.position_x + delta.x);
    result.position_y = clamped_position(start.values.position_y + delta.y);
  }
  return result;
}

TransformBoxValues transform_box_reset(const TransformBox& start, TransformBoxPart part) noexcept {
  const TransformBoxValues neutral;
  auto result = start.values;
  if (transform_box_resizes(part)) {
    result.scale_x = neutral.scale_x;
    result.scale_y = neutral.scale_y;
  } else if (part == TransformBoxPart::rotate) {
    result.rotation = neutral.rotation;
  } else if (part == TransformBoxPart::pivot) {
    return moved_pivot(start, {-start.values.pivot_x, -start.values.pivot_y});
  } else {
    result.position_x = neutral.position_x;
    result.position_y = neutral.position_y;
  }
  return result;
}

}  // namespace vecto::ui::windows
