// GAME-034: queries on clip and bounds shapes and attach points (clip_bounds.hpp).

#include "vecto_runtime/clip_bounds.hpp"

#include <cmath>

namespace vecto_runtime {

namespace {

std::uint32_t find_shape(const Character& character, std::string_view name, ShapeKind kind) noexcept {
  for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
    const ShapeRecord shape = character.shape(index);
    if (shape.kind == static_cast<std::uint32_t>(kind) && character.string(shape.name) == name) {
      return index;
    }
  }
  return kNone;
}

bool invert(const double frame[6], double out[6]) noexcept {
  const double determinant = frame[0] * frame[3] - frame[1] * frame[2];
  if (determinant == 0.0 || !std::isfinite(determinant)) {
    out[0] = 1.0;
    out[1] = 0.0;
    out[2] = 0.0;
    out[3] = 1.0;
    out[4] = 0.0;
    out[5] = 0.0;
    return false;
  }
  const double a = frame[3] / determinant;
  const double b = -frame[1] / determinant;
  const double c = -frame[2] / determinant;
  const double d = frame[0] / determinant;
  out[0] = a;
  out[1] = b;
  out[2] = c;
  out[3] = d;
  out[4] = -(a * frame[4] + c * frame[5]);
  out[5] = -(b * frame[4] + d * frame[5]);
  return true;
}

// Winding number of the shape's contours around the node-frame point (x, y).
int winding(const Character& character, const ShapeRecord& shape, double x, double y) noexcept {
  int total = 0;
  for (std::uint32_t contour_index = 0; contour_index < shape.contour_count; ++contour_index) {
    const ShapeContourRecord contour = character.shape_contour(shape.first_contour + contour_index);
    for (std::uint32_t index = 0; index < contour.point_count; ++index) {
      const ShapePointRecord a = character.shape_point(contour.first_point + index);
      const std::uint32_t next = index + 1 == contour.point_count ? 0 : index + 1;
      const ShapePointRecord b = character.shape_point(contour.first_point + next);
      const double ax = a.x;
      const double ay = a.y;
      const double bx = b.x;
      const double by = b.y;
      // The edge's side of the point: positive when the point is left of a -> b.
      const double side = (bx - ax) * (y - ay) - (x - ax) * (by - ay);
      if (ay <= y) {
        if (by > y && side > 0.0) {
          ++total;
        }
      } else if (by <= y && side < 0.0) {
        --total;
      }
    }
  }
  return total;
}

}  // namespace

std::uint32_t find_bounds(const Character& character, std::string_view name) noexcept {
  return find_shape(character, name, ShapeKind::bounds);
}

std::uint32_t find_clip(const Character& character, std::string_view name) noexcept {
  return find_shape(character, name, ShapeKind::clip);
}

std::uint32_t find_attach_point(const Character& character, std::string_view name) noexcept {
  for (std::uint32_t index = 0; index < character.attach_point_count(); ++index) {
    if (character.string(character.attach_point(index).name) == name) {
      return index;
    }
  }
  return kNone;
}

std::uint32_t clip_of_slot(const Character& character, std::uint32_t slot) noexcept {
  for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
    const ShapeRecord shape = character.shape(index);
    for (std::uint32_t entry = 0; entry < shape.slot_count; ++entry) {
      if (character.clip_slot(shape.first_slot + entry) == slot) {
        return index;
      }
    }
  }
  return kNone;
}

bool shape_inverse_frame(const Instance& instance, std::uint32_t shape, double frame[6]) noexcept {
  double carried[6];
  double joint[6];
  instance.node_frames(instance.character().shape(shape).node, carried, joint);
  return invert(carried, frame);
}

bool shape_contains(const Instance& instance, std::uint32_t shape, double x, double y) noexcept {
  double to_node[6];
  if (!shape_inverse_frame(instance, shape, to_node)) {
    return false;  // the node is collapsed: its shape covers nothing
  }
  const double local_x = to_node[0] * x + to_node[2] * y + to_node[4];
  const double local_y = to_node[1] * x + to_node[3] * y + to_node[5];
  const ShapeRecord record = instance.character().shape(shape);
  const int count = winding(instance.character(), record, local_x, local_y);
  if (record.fill_rule == static_cast<std::uint32_t>(ShapeFillRule::even_odd)) {
    return (count % 2) != 0;
  }
  return count != 0;
}

std::uint32_t hit_test_bounds(const Instance& instance, double x, double y) noexcept {
  const Character& character = instance.character();
  for (std::uint32_t index = 0; index < character.shape_count(); ++index) {
    if (character.shape(index).kind == static_cast<std::uint32_t>(ShapeKind::bounds) &&
        shape_contains(instance, index, x, y)) {
      return index;
    }
  }
  return kNone;
}

void attach_point_frame(const Instance& instance, std::uint32_t point, double frame[6]) noexcept {
  double carried[6];
  instance.node_frames(instance.character().attach_point(point).node, carried, frame);
}

}  // namespace vecto_runtime
