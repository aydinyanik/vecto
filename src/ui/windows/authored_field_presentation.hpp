#pragma once
#include "animation_field_surface.hpp"
#include "../numeric_field_paint.hpp"
#include "vecto/core/animation.hpp"
#include <span>

namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
struct AuthoredFieldUnitContext {
  std::optional<core::LengthUnit> unit;
  double simulation_scale{1.0};
};
AuthoredFieldUnitContext authored_field_unit_context(core::EditorServices& editor);
ui::NumericFieldUnits authored_field_units(const AuthoredFieldUnitContext& context, std::string_view property);
ui::NumericFieldUnits authored_field_units(core::EditorServices& editor, std::string_view property);
struct AuthoredFieldPresentation {
  std::size_t eligible{}, tracked{}, current{}, disabled{};
  bool color{}, color_property{}, editable{true}, swatch_linked{};
  AnimationFieldSurface::State state{AnimationFieldSurface::State::none};
  // Why the selected animation layer refuses this field; empty when it can be edited.
  std::string layer_refusal;
};
AuthoredFieldPresentation authored_field_presentation(core::EditorServices& editor,
    std::span<const core::AnimationPropertyAddress> addresses, bool known_editable = false);
void paint_authored_field(QPainter& painter, QRect rect, const QWidget& theme,
    AnimationFieldSurface::State state, bool preserve_color = false,
    bool graph_driven = false, bool instance_override = false, bool solved = false);
}
