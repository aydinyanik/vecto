#include "vecto/core/primitive_frame.hpp"
#include "vecto/core/star.hpp"
#include "vecto/core/document.hpp"
#include "barcode_geometry.hpp"

namespace vecto::core {

Rect primitive_reference_frame(const PrimitiveIntent& primitive) {
  double width = primitive.width, height = primitive.height;
  switch (primitive.kind) {
    case PrimitiveKind::parametric_3d: {
      const auto half = parametric_3d_half_extents(primitive.parametric_3d);
      return {-half[0], -half[1], half[0] * 2, half[1] * 2};
    }
    case PrimitiveKind::barcode:
      return barcode_bounds(primitive.barcode.read());
    case PrimitiveKind::star:
      return make_star_path(primitive).bounds;
    // Sweeps reveal a stable circle frame. The visible arc bounds would change
    // its fit and anchor throughout a sweep animation.
    case PrimitiveKind::arc: case PrimitiveKind::pie:
    case PrimitiveKind::polygon: case PrimitiveKind::donut:
    case PrimitiveKind::spiral: case PrimitiveKind::gear: case PrimitiveKind::rose:
    case PrimitiveKind::maurer_rose: case PrimitiveKind::hypocycloid:
      width = height = 2 * primitive.radius; break;
    case PrimitiveKind::tetromino:
      width = 4 * primitive.size; height = 2 * primitive.size; break;
    case PrimitiveKind::qr_code:
      width = height = primitive.qr_code.size; break;
    case PrimitiveKind::line:
      height = 0; break;
    // A Background's frame is its artboard's, whose local origin is top-left.
    case PrimitiveKind::background:
    case PrimitiveKind::material:
      return {0, 0, width, height};
    default: break;
  }
  return {-width / 2, -height / 2, width, height};
}

bool primitive_supports_frame_resize(PrimitiveKind kind) noexcept {
  switch (kind) {
    case PrimitiveKind::rectangle: case PrimitiveKind::circle: case PrimitiveKind::capsule: case PrimitiveKind::cross:
    case PrimitiveKind::arrow: case PrimitiveKind::trapezoid: case PrimitiveKind::parallelogram:
    case PrimitiveKind::speech_bubble: case PrimitiveKind::heart: case PrimitiveKind::cloud:
    case PrimitiveKind::crescent: case PrimitiveKind::teardrop: case PrimitiveKind::grid:
    case PrimitiveKind::pattern_grid:
    case PrimitiveKind::lissajous: return true;
    default: return false;
  }
}

PrimitiveIntent artboard_sized_primitive(const Document& document, const PrimitiveIntent& primitive) {
  auto sized = primitive;
  if (artboard_frame_primitive(primitive.kind))
    if (const auto* board = document.owning_artboard(primitive.id)) {
      sized.width = board->width;
      sized.height = board->height;
      sized.corner_radius = 0;
    }
  return sized;
}

} // namespace vecto::core
