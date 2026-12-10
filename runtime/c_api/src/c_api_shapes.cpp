// GAME-034: clips, bounds and attach points (vecto_runtime.h, "Clips, bounds and attach
// points"; runtime/spec/format.md section 23). Nothing here allocates.

#include "c_api_internal.hpp"

#include "vecto_runtime/clip_bounds.hpp"

#include <cmath>

namespace {

using vecto_runtime::Character;
using vecto_runtime::kNone;

bool shape_element(std::uint32_t element) noexcept {
  return element == VRT_ELEMENT_CLIP || element == VRT_ELEMENT_BOUNDS;
}

std::uint32_t kind_count(const Character& core, std::uint32_t element) noexcept {
  const std::uint32_t clips = vrt_detail::clip_count(core);
  return element == VRT_ELEMENT_CLIP ? clips : core.shape_count() - clips;
}

vrt_transform transform_of(const double frame[6]) noexcept {
  return vrt_transform{frame[0], frame[1], frame[2], frame[3], frame[4], frame[5]};
}

}  // namespace

extern "C" {

vrt_result VRT_CALL vrt_character_shape(const vrt_character* character, uint32_t element, uint32_t index,
                                        vrt_shape_info* out) {
  constexpr const char* kFunction = "vrt_character_shape";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  VRT_REQUIRE(shape_element(element), kFunction, "element must be VRT_ELEMENT_CLIP or VRT_ELEMENT_BOUNDS");
  const Character& core = character->core;
  VRT_REQUIRE_INDEX(index, kind_count(core, element), kFunction, "shape");
  const vecto_runtime::ShapeRecord shape = core.shape(vrt_detail::shape_index(core, element == VRT_ELEMENT_BOUNDS, index));
  vrt_shape_info info{};
  info.node = shape.node;
  info.fill_rule = shape.fill_rule;
  info.contour_count = shape.contour_count;
  for (std::uint32_t contour = 0; contour < shape.contour_count; ++contour) {
    info.point_count += core.shape_contour(shape.first_contour + contour).point_count;
  }
  info.slot_count = shape.slot_count;
  info.name = vrt_detail::string_of(core.string(shape.name));
  VRT_REQUIRE(vrt_detail::write_sized(out, info), kFunction, "out->struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_shape_data(const vrt_character* character, uint32_t element, uint32_t index,
                                             uint32_t* contour_point_counts, float* xy, uint32_t* slots) {
  constexpr const char* kFunction = "vrt_character_shape_data";
  VRT_REQUIRE(character != nullptr, kFunction, "character is NULL");
  VRT_REQUIRE(shape_element(element), kFunction, "element must be VRT_ELEMENT_CLIP or VRT_ELEMENT_BOUNDS");
  const Character& core = character->core;
  VRT_REQUIRE_INDEX(index, kind_count(core, element), kFunction, "shape");
  const vecto_runtime::ShapeRecord shape = core.shape(vrt_detail::shape_index(core, element == VRT_ELEMENT_BOUNDS, index));
  std::uint32_t written = 0;
  for (std::uint32_t contour = 0; contour < shape.contour_count; ++contour) {
    const vecto_runtime::ShapeContourRecord record = core.shape_contour(shape.first_contour + contour);
    if (contour_point_counts != nullptr) {
      contour_point_counts[contour] = record.point_count;
    }
    for (std::uint32_t point = 0; point < record.point_count && xy != nullptr; ++point) {
      const vecto_runtime::ShapePointRecord value = core.shape_point(record.first_point + point);
      xy[2 * written] = value.x;
      xy[2 * written + 1] = value.y;
      ++written;
    }
  }
  for (std::uint32_t entry = 0; entry < shape.slot_count && slots != nullptr; ++entry) {
    slots[entry] = core.clip_slot(shape.first_slot + entry);
  }
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_attach_point_node(const vrt_character* character, uint32_t point, uint32_t* node) {
  constexpr const char* kFunction = "vrt_character_attach_point_node";
  VRT_REQUIRE(character != nullptr && node != nullptr, kFunction, "character or node is NULL");
  VRT_REQUIRE_INDEX(point, character->core.attach_point_count(), kFunction, "attach point");
  *node = character->core.attach_point(point).node;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_point_in_shape(const vrt_instance* instance, uint32_t element, uint32_t index,
                                                double x, double y, int32_t* inside) {
  constexpr const char* kFunction = "vrt_instance_point_in_shape";
  VRT_REQUIRE(instance != nullptr && inside != nullptr, kFunction, "instance or inside is NULL");
  VRT_REQUIRE(shape_element(element), kFunction, "element must be VRT_ELEMENT_CLIP or VRT_ELEMENT_BOUNDS");
  VRT_REQUIRE(std::isfinite(x) && std::isfinite(y), kFunction, "the point is not finite");
  const Character& core = instance->owner->core;
  VRT_REQUIRE_INDEX(index, kind_count(core, element), kFunction, "shape");
  if (!instance->posed) {
    return vrt_detail::fail(VRT_ERROR_STATE, kFunction, "the instance has not posed yet");
  }
  const std::uint32_t shape = vrt_detail::shape_index(core, element == VRT_ELEMENT_BOUNDS, index);
  *inside = vecto_runtime::shape_contains(instance->core, shape, x, y) ? 1 : 0;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_hit_test_bounds(const vrt_instance* instance, double x, double y, uint32_t* bounds) {
  constexpr const char* kFunction = "vrt_instance_hit_test_bounds";
  VRT_REQUIRE(instance != nullptr && bounds != nullptr, kFunction, "instance or bounds is NULL");
  VRT_REQUIRE(std::isfinite(x) && std::isfinite(y), kFunction, "the point is not finite");
  if (!instance->posed) {
    return vrt_detail::fail(VRT_ERROR_STATE, kFunction, "the instance has not posed yet");
  }
  const std::uint32_t shape = vecto_runtime::hit_test_bounds(instance->core, x, y);
  *bounds = shape == kNone ? VRT_NONE : shape - vrt_detail::clip_count(instance->owner->core);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_attach_point_transform(const vrt_instance* instance, uint32_t point,
                                                            vrt_transform* out) {
  constexpr const char* kFunction = "vrt_instance_get_attach_point_transform";
  VRT_REQUIRE(instance != nullptr && out != nullptr, kFunction, "instance or out is NULL");
  VRT_REQUIRE_INDEX(point, instance->owner->core.attach_point_count(), kFunction, "attach point");
  if (!instance->posed) {
    return vrt_detail::fail(VRT_ERROR_STATE, kFunction, "the instance has not posed yet");
  }
  double frame[6];
  vecto_runtime::attach_point_frame(instance->core, point, frame);
  *out = transform_of(frame);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_instance_get_shape_inverse_transform(const vrt_instance* instance, uint32_t element,
                                                             uint32_t index, vrt_transform* out) {
  constexpr const char* kFunction = "vrt_instance_get_shape_inverse_transform";
  VRT_REQUIRE(instance != nullptr && out != nullptr, kFunction, "instance or out is NULL");
  VRT_REQUIRE(shape_element(element), kFunction, "element must be VRT_ELEMENT_CLIP or VRT_ELEMENT_BOUNDS");
  const Character& core = instance->owner->core;
  VRT_REQUIRE_INDEX(index, kind_count(core, element), kFunction, "shape");
  if (!instance->posed) {
    return vrt_detail::fail(VRT_ERROR_STATE, kFunction, "the instance has not posed yet");
  }
  double frame[6];
  (void)vecto_runtime::shape_inverse_frame(instance->core, vrt_detail::shape_index(core, element == VRT_ELEMENT_BOUNDS, index),
                                           frame);
  *out = transform_of(frame);
  return VRT_OK;
}

}  // extern "C"
