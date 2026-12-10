#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/barcode_options.hpp"
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {

// A drag-start primitive snapshot produces authored edits and local bounds.
// No evaluated outline is ever installed into the document.
struct ShapeResizePlan final {
  std::vector<PropertyEdit> edits;
  Rect bounds;
};

inline bool radial_shape(PrimitiveKind kind) noexcept {
  return kind == PrimitiveKind::arc || kind == PrimitiveKind::pie ||
      kind == PrimitiveKind::star || kind == PrimitiveKind::polygon ||
      kind == PrimitiveKind::donut || kind == PrimitiveKind::spiral ||
      kind == PrimitiveKind::gear || kind == PrimitiveKind::rose ||
      kind == PrimitiveKind::maurer_rose;
}

inline ShapeResizePlan primitive_shape_resize(const PrimitiveIntent& start,
                                               Point factors,
                                               bool resize_x = true, bool resize_y = true) {
  auto next = start;
  ShapeResizePlan plan;
  const auto number = [&](std::string_view id, double& target, double value) {
    target = value;
    plan.edits.push_back({std::string(id), value});
  };
  if (start.kind == PrimitiveKind::barcode) {
    auto intent = start.barcode.read();
    const bool fixed_ratio = barcode_fixed_ratio(intent);
    const double x = resize_x ? std::abs(factors.x) : 1.0;
    const double y = resize_y ? std::abs(factors.y) : 1.0;
    const double scale = fixed_ratio
        ? (std::abs(x - 1.0) >= std::abs(y - 1.0) ? x : y) : x;
    const double original_module = intent.module_size;
    const double module = std::clamp(original_module * scale, 0.01, 10000.0);
    if (module != intent.module_size) {
      number("primitive.barcode.module_size", intent.module_size, module);
    }
    if (!fixed_ratio) {
      const double height = barcode_effective_height(start.barcode.read()) * y *
          original_module / intent.module_size;
      const auto range = barcode_height_range(intent);
      const double constrained = std::clamp(height, range.minimum, range.maximum);
      if ((x != 1.0 || y != 1.0) && constrained != intent.height) {
        number("primitive.barcode.height", intent.height, constrained);
      }
    }
    next.barcode.assign(std::move(intent));
  } else if (radial_shape(start.kind)) {
    const double factor = std::abs(factors.x - 1.0) >= std::abs(factors.y - 1.0)
        ? factors.x : factors.y;
    number(kPrimitiveRadius, next.radius, start.radius * factor);
    if (start.kind == PrimitiveKind::star || start.kind == PrimitiveKind::donut ||
        start.kind == PrimitiveKind::spiral || start.kind == PrimitiveKind::gear)
      number(kPrimitiveInnerRadius, next.inner_radius, start.inner_radius * factor);
    if (start.kind == PrimitiveKind::gear)
      number(kPrimitiveHoleRadius, next.hole_radius, start.hole_radius * factor);
  } else {
    if (start.kind == PrimitiveKind::grid && start.grid_spacing_linked) {
      const double factor = std::abs(factors.x - 1.0) >= std::abs(factors.y - 1.0)
          ? factors.x : factors.y;
      factors = {factor, factor};
      resize_x = resize_y = true;
    }
    if (resize_x) number(kPrimitiveWidth, next.width, start.width * factors.x);
    if (resize_y && start.kind != PrimitiveKind::line)
      number(kPrimitiveHeight, next.height, start.height * factors.y);
  }
  // Normal centered frames need no topology generation (notably dense grids).
  if (start.kind == PrimitiveKind::rectangle || start.kind == PrimitiveKind::circle ||
      start.kind == PrimitiveKind::capsule ||
      (start.kind == PrimitiveKind::grid && start.grid_random_offset == Point{} &&
       start.grid_random_rotation == 0.0 && start.grid_random_scale == 0.0))
    plan.bounds = {-next.width * 0.5, -next.height * 0.5, next.width, next.height};
  else
    plan.bounds = make_primitive_path(next).bounds;
  return plan;
}

}  // namespace vecto::core
