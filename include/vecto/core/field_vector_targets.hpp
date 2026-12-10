#pragma once

#include <array>
#include <string_view>
#include <string>
#include <optional>
#include <memory>

namespace vecto::core {
// Compound Field addresses alias existing continuous component inputs. They do
// not introduce a second authored property or apply an All assignment twice.
struct FieldVectorTarget {
  std::string_view property, label, x, y;
};
inline constexpr std::array kFieldVectorTargets{
    FieldVectorTarget{"effector.position", "Position XY", "effector.position.x", "effector.position.y"},
    FieldVectorTarget{"effector.scale", "Scale XY", "effector.scale.x", "effector.scale.y"},
    FieldVectorTarget{"transform.position", "Position XY", "transform.position_x", "transform.position_y"},
    FieldVectorTarget{"transform.scale", "Scale XY", "transform.scale_x", "transform.scale_y"},
    FieldVectorTarget{"transform.pivot", "Pivot XY", "transform.pivot_x", "transform.pivot_y"},
    FieldVectorTarget{"transform_modifier.position", "Position XY", "transform_modifier.position_x", "transform_modifier.position_y"},
    FieldVectorTarget{"transform_modifier.scale", "Scale XY", "transform_modifier.scale_x", "transform_modifier.scale_y"},
    FieldVectorTarget{"transform_modifier.pivot", "Pivot XY", "transform_modifier.pivot_x", "transform_modifier.pivot_y"},
    FieldVectorTarget{"shadow_offset", "Offset XY", "shadow_x", "shadow_y"},
    FieldVectorTarget{"radial_blur_center", "Center XY", "radial_blur_center_x", "radial_blur_center_y"},
    FieldVectorTarget{"kaleidoscope.center", "Center XY", "kaleidoscope.center_x", "kaleidoscope.center_y"},
    FieldVectorTarget{"kaleidoscope.source", "Source Offset XY", "kaleidoscope.source_x", "kaleidoscope.source_y"},
    FieldVectorTarget{"slice.position", "Position XY", "slice.position_x", "slice.position_y"},
    FieldVectorTarget{"slice.scale", "Scale XY", "slice.scale_x", "slice.scale_y"},
    FieldVectorTarget{"noise.offset", "Offset XY", "noise.offset_x", "noise.offset_y"},
    FieldVectorTarget{"noise.scale", "Scale XY", "noise.scale_x", "noise.scale_y"},
    FieldVectorTarget{"scalar_noise.offset", "Offset XY", "scalar_noise.offset_x", "scalar_noise.offset_y"},
    FieldVectorTarget{"scalar_noise.scale", "Scale XY", "scalar_noise.scale_x", "scalar_noise.scale_y"},
    FieldVectorTarget{"radial.center", "Center XY", "radial.center.x", "radial.center.y"},
    FieldVectorTarget{"deformer.mobius.a", "A (Real / Imaginary)", "deformer.mobius.a.real", "deformer.mobius.a.imaginary"},
    FieldVectorTarget{"deformer.mobius.b", "B (Real / Imaginary)", "deformer.mobius.b.real", "deformer.mobius.b.imaginary"},
    FieldVectorTarget{"deformer.mobius.c", "C (Real / Imaginary)", "deformer.mobius.c.real", "deformer.mobius.c.imaginary"},
    FieldVectorTarget{"deformer.mobius.d", "D (Real / Imaginary)", "deformer.mobius.d.real", "deformer.mobius.d.imaginary"},
    FieldVectorTarget{"deformer.julia.c", "C (Real / Imaginary)", "deformer.julia.c.real", "deformer.julia.c.imaginary"},
    FieldVectorTarget{"grid.random_offset", "Position XY", "grid.random_offset.x", "grid.random_offset.y"},
    FieldVectorTarget{"grid.size", "Grid Size XY", "grid.width", "grid.height"},
    FieldVectorTarget{"layout.size", "Layout · Size XY", "layout.width", "layout.height"},
    FieldVectorTarget{"layout.size_percent", "Layout · Size % XY", "layout.width_percent", "layout.height_percent"},
    FieldVectorTarget{"layout.min_size", "Layout · Minimum Size XY", "layout.min_width", "layout.min_height"},
    FieldVectorTarget{"layout.max_size", "Layout · Maximum Size XY", "layout.max_width", "layout.max_height"},
    FieldVectorTarget{"layout_item.size", "Item · Slot Size XY", "layout_item.width", "layout_item.height"},
    FieldVectorTarget{"layout_item.size_percent", "Item · Slot Size % XY", "layout_item.width_percent", "layout_item.height_percent"},
    FieldVectorTarget{"layout_item.min_size", "Item · Minimum Size XY", "layout_item.min_width", "layout_item.min_height"},
    FieldVectorTarget{"layout_item.max_size", "Item · Maximum Size XY", "layout_item.max_width", "layout_item.max_height"}};

// A resolved address owns its strings: tag-qualified targets have runtime UUIDs.
struct ResolvedFieldVectorTarget : FieldVectorTarget {
  std::shared_ptr<const std::array<std::string,3>> storage{};
};
inline std::optional<ResolvedFieldVectorTarget> material_field_vector(std::string_view property) {
  constexpr std::string_view prefix="surface_material_tag.";
  const auto mapping=property.find(".mapping.",prefix.size());
  if(!property.starts_with(prefix) || mapping==std::string_view::npos || mapping==prefix.size())return {};
  const auto member=property.substr(mapping+9);
  const bool scale=member=="scale" || member=="scale_u" || member=="scale_v";
  if(!scale && member!="position" && member!="offset_u" && member!="offset_v")return {};
  const auto base=std::string(property.substr(0,mapping+9));
  auto storage=std::make_shared<const std::array<std::string,3>>(std::array{base+(scale?"scale":"position"),base+(scale?"scale_u":"offset_u"),base+(scale?"scale_v":"offset_v")});
  return ResolvedFieldVectorTarget{{(*storage)[0],scale?"Scale UV":"Position UV",(*storage)[1],(*storage)[2]},std::move(storage)};
}
inline std::optional<ResolvedFieldVectorTarget> field_vector_target(std::string_view property) {
  for (const auto& target : kFieldVectorTargets) if (target.property == property)
    return ResolvedFieldVectorTarget{target,{}};
  auto target=material_field_vector(property);
  return target && target->property==property ? target : std::nullopt;
}
inline std::optional<ResolvedFieldVectorTarget> field_vector_component(std::string_view property) {
  for (const auto& target : kFieldVectorTargets) if (target.x == property || target.y == property)
    return ResolvedFieldVectorTarget{target,{}};
  auto target=material_field_vector(property);
  return target && (target->x==property || target->y==property) ? target : std::nullopt;
}
} // namespace vecto::core
