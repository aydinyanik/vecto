#include "authored_field_presentation.hpp"
#include "vecto/core/session_commands.hpp"
#include "animation_key_button.hpp"
#include "ui_theme.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/length_properties.hpp"
#include "vecto/core/physics.hpp"

namespace vecto::ui::windows {
AuthoredFieldUnitContext authored_field_unit_context(core::EditorServices& editor) {
  const auto* board = editor.session.document().find_artboard(editor.session.active_artboard_id());
  const auto* world = board ? editor.session.document().physics.physics_world(board->id) : nullptr;
  return {board ? std::optional{board->settings.unit} : std::nullopt,
      world ? world->units_per_meter : core::PhysicsWorldIntent{}.units_per_meter};
}
ui::NumericFieldUnits authored_field_units(const AuthoredFieldUnitContext& context, std::string_view property) {
  return {core::property_is_length(property) ? context.unit : std::nullopt,
      core::property_is_simulation_length(property) ? context.simulation_scale : 1.0};
}
ui::NumericFieldUnits authored_field_units(core::EditorServices& editor, std::string_view property) {
  return authored_field_units(authored_field_unit_context(editor), property);
}
AuthoredFieldPresentation authored_field_presentation(core::EditorServices& editor,
    std::span<const core::AnimationPropertyAddress> addresses, bool known_editable) {
  AuthoredFieldPresentation result;
  const auto& document = editor.session.document();
  for (const auto& [owner, property] : addresses) {
    result.swatch_linked |= core::swatch_linked_field(document, {owner, property});
    const auto type = core::animatable_property_type(document, owner, property);
    if (!type) continue;
    ++result.eligible;
    if (result.layer_refusal.empty()) result.layer_refusal = core::selected_layer_channel_refusal(document, owner, property);
    result.color_property |= *type == core::AnimationValueType::color;
    result.editable &= known_editable || core::animation_component_editable(document, {owner, property});
    const auto* track = document.find_container_animation_track(owner, property);
    if (!track) continue;
    ++result.tracked;
    result.color |= track->value_type == core::AnimationValueType::color;
    if (!track->enabled) { ++result.disabled; continue; }
    if (std::ranges::find(track->keys, editor.timeline.current_frame(), &core::AnimationKey::frame) != track->keys.end())
      ++result.current;
  }
  using State = AnimationFieldSurface::State;
  result.state = result.tracked == 0 ? State::none
      : result.tracked != result.eligible || (result.disabled && result.disabled != result.eligible) ||
        (result.current && result.current != result.eligible) ? State::mixed
      : result.disabled == result.eligible ? State::disabled
      : result.current == result.eligible ? State::current : State::between;
  return result;
}
void paint_authored_field(QPainter& painter, QRect rect, const QWidget& theme,
    AnimationFieldSurface::State state, bool preserve_color, bool graph_driven, bool instance_override, bool solved) {
  painter.save(); painter.translate(rect.topLeft()); rect.moveTopLeft({0, 0});
  painter.setRenderHint(QPainter::Antialiasing);
  const bool borderless = control_border_color(QColor(Qt::white), &theme).alpha() == 0;
  const auto underline = [&] { painter.drawLine(5, rect.height()-3, rect.width()-5, rect.height()-3); };
  const qreal radius = ui_corner_radius(3, &theme);
  if (graph_driven) { painter.setPen(QPen(theme_color(QColor("#6AAFE0"), &theme), 2)); underline(); }
  if (solved) {
    painter.setPen(QPen(theme_color(QColor("#6AAFE0"), &theme), 1.5)); painter.setBrush(Qt::NoBrush);
    if (borderless) underline(); else painter.drawRoundedRect(QRectF(rect).adjusted(1,1,-1,-1),radius,radius);
  }
  if (instance_override) {
    painter.setPen(Qt::NoPen); painter.setBrush(theme_color(QColor("#4FA3E0"), &theme));
    painter.drawPolygon(QPolygonF{QPointF(1,1),QPointF(9,1),QPointF(1,9)});
  }
  using State = AnimationFieldSurface::State;
  if (state != State::none) {
    QPen pen(animation_key_color(state == State::disabled ? 85 : 225), state == State::current && preserve_color ? 2.0 : 1.0);
    if (state == State::disabled || state == State::mixed) pen.setStyle(Qt::DashLine);
    painter.setPen(borderless ? QPen(Qt::NoPen) : pen);
    painter.setBrush(state == State::current && !preserve_color ? QBrush(animation_key_fill()) : QBrush(Qt::NoBrush));
    painter.drawRoundedRect(QRectF(rect).adjusted(1,1,-1,-1),radius,radius);
    if (borderless) { painter.setPen(pen); underline(); }
  }
  painter.restore();
}
}
