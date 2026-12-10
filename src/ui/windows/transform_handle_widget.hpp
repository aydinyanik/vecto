#pragma once

#include <QtGui/QPolygonF>

#include <array>
#include <cstddef>
#include <cstdint>

namespace vecto::ui::windows {

using SelectionQuad = std::array<QPointF, 4>;

class NativeSelectionOverlay final {
 public:
  NativeSelectionOverlay() = default;

  static SelectionQuad quad_from_rect(QRect box);

  void set_selection(SelectionQuad quad, bool with_rotation_stem);

  void set_selection(QRect box, bool with_rotation_stem);

  void set_overlay_visible(bool visible);

  void raise_segments();

  [[nodiscard]] QRect selection_geometry() const noexcept;
  [[nodiscard]] const SelectionQuad& selection_quad() const noexcept;
  [[nodiscard]] bool overlay_visible() const noexcept;

 private:
  SelectionQuad selection_{};
  bool rotation_stem_{};
  bool visible_{};
};

enum class TransformHandle : std::uint8_t {
  north_west, north, north_east, east, south_east, south, south_west, west, rotate,
  pivot, bend_strength, primitive_parameter_0, primitive_parameter_1, primitive_parameter_2,
  primitive_parameter_3, primitive_parameter_4, primitive_parameter_5,
  primitive_parameter_6, deformer_secondary, deformer_tertiary, deformer_quaternary,
  effect_offset, effect_radius,
  field_position, field_rotation, field_width, field_height, field_radius,
  extrude_vector, field_size, field_depth,
  projected_light, projected_anchor, projected_reach, projected_spread,
  projected_rotation,
  layout_width, layout_height, layout_left, layout_top, layout_right, layout_bottom,
  layout_gap, layout_line_gap, maze_start, maze_end,
  transition_progress, transition_softness, transition_position,
  transition_angle, transition_scale, transition_spacing,
  perspective_0, perspective_1, perspective_2, perspective_3,
  perspective_4, perspective_5, perspective_6, perspective_7, perspective_8,
  corner_pin_0, corner_pin_1, corner_pin_2, corner_pin_3,
  corner_pin_4, corner_pin_5, corner_pin_6, corner_pin_7,
  effect_strength, mask_feather, spectral_position, spectral_direction, spectral_width,
  // A selected graph node's handles (procedural-materials.md 6.3), in their layout order.
  graph_node_0, graph_node_1, graph_node_2, graph_node_3,
  graph_node_4, graph_node_5, graph_node_6, graph_node_7,
  // A Transform FX's or Transform node's box (transform_box.hpp), in TransformBoxPart order.
  transform_box_north_west, transform_box_north, transform_box_north_east, transform_box_east,
  transform_box_south_east, transform_box_south, transform_box_south_west, transform_box_west,
  transform_box_rotate, transform_box_pivot, transform_box_move
};
inline constexpr std::size_t kGraphNodeHandleCount = 8;
[[nodiscard]] constexpr bool is_graph_node_handle(TransformHandle handle) noexcept {
  return handle >= TransformHandle::graph_node_0 && handle <= TransformHandle::graph_node_7;
}
[[nodiscard]] constexpr bool is_transform_box_handle(TransformHandle handle) noexcept {
  return handle >= TransformHandle::transform_box_north_west && handle <= TransformHandle::transform_box_move;
}
[[nodiscard]] constexpr std::size_t transform_box_part_index(TransformHandle handle) noexcept {
  return static_cast<std::size_t>(handle) - static_cast<std::size_t>(TransformHandle::transform_box_north_west);
}
[[nodiscard]] constexpr bool is_spectral_handle(TransformHandle handle) noexcept {
  return handle >= TransformHandle::spectral_position && handle <= TransformHandle::spectral_width;
}
[[nodiscard]] constexpr bool is_corner_pin_handle(TransformHandle handle) noexcept {
  return handle >= TransformHandle::corner_pin_0 && handle <= TransformHandle::corner_pin_7;
}
[[nodiscard]] constexpr bool is_effect_handle(TransformHandle handle) noexcept {
  return is_spectral_handle(handle) || is_corner_pin_handle(handle) || handle == TransformHandle::effect_offset || handle == TransformHandle::effect_radius || handle == TransformHandle::effect_strength ||
      (handle >= TransformHandle::projected_light && handle <= TransformHandle::projected_rotation) ||
      (handle >= TransformHandle::transition_progress && handle <= TransformHandle::transition_spacing);
}

}  // namespace vecto::ui::windows
