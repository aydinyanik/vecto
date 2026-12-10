#include "product_canvas.hpp"
#include "../tablet_input.hpp"
#include "effect_handle_properties.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/paint_tip.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

// Keying and the animation menu of on-canvas parameter handles.
std::vector<core::AnimationPropertyAddress> ProductCanvas::parameter_handle_animation_addresses(TransformHandle handle) const {
  if (is_graph_node_handle(handle)) return graph_node_handle_addresses(handle);
  if (is_transform_box_handle(handle)) return transform_box_addresses(handle);
  if (editor_.node_graphs.graph_viewport_field()) return graph_field_handle_addresses(handle);
  if (handle >= TransformHandle::perspective_0 && handle <= TransformHandle::perspective_8) {
    const auto owner = perspective_handle_owner();
    if (!owner) return {};
    const auto handles = perspective_handles();
    const auto index = static_cast<unsigned>(handle) - static_cast<unsigned>(TransformHandle::perspective_0);
    std::vector<core::AnimationPropertyAddress> addresses;
    if (index < handles.size()) for (const auto& property : handles[index].properties)
      addresses.push_back({core::perspective_property_owner(editor_.session.document(), *owner, property), property});
    return addresses;
  }
  if (editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary) return {};
  if (is_effect_handle(handle)) {
    if (is_spectral_handle(handle)) return spectral_handle_addresses(handle);
    if (const auto graph = corner_pin_graph_handle_addresses(handle)) return *graph;
    const auto layout = effect_handle_layout();
    std::vector<core::AnimationPropertyAddress> addresses;
    if (layout.center || layout.corner_pin) for (const auto name : effect_handle_property_names(layout.effect, handle))
      addresses.push_back({layout.selection.definition, core::effect_animation_property(layout.selection.effect, name)});
    if (!addresses.empty()) return addresses;
  }
  const auto owner = *editor_.session.selection().primary;
  std::vector<std::string_view> properties;
  if (handle == TransformHandle::pivot && !origin_circle()) {
    // Moving the pivot compensates Position to preserve the object's geometry.
    properties = {core::kTransformOriginX, core::kTransformOriginY,
                  core::kTransformPositionX, core::kTransformPositionY};
  } else if (const auto* field = editor_.session.displayed_document().find_field(owner)) {
    switch (handle) {
      case TransformHandle::field_position:
        properties = {core::kTransformPositionX, core::kTransformPositionY}; break;
      case TransformHandle::field_rotation:
        properties = {core::kTransformRotation}; break;
      case TransformHandle::field_width: case TransformHandle::field_radius:
        properties = {core::kFieldSizeX}; break;
      case TransformHandle::field_height:
        properties = {core::kFieldSizeY}; break;
      case TransformHandle::field_depth:
        properties = {core::kFieldDepth}; break;
      case TransformHandle::field_size:
        properties = {core::kFieldSizeX};
        if (field->kind != core::FieldKind::radial) properties.push_back(core::kFieldSizeY);
        break;
      default: break;
    }
  } else if (const auto* deformer = editor_.session.displayed_document().find_bend(owner)) {
    // Use the sampled mode and exactly the channels written by the drag route.
    const std::size_t index = handle == TransformHandle::bend_strength ? 0 :
        handle == TransformHandle::deformer_secondary ? 1 :
        handle == TransformHandle::deformer_tertiary ? 2 :
        handle == TransformHandle::deformer_quaternary ? 3 : 4;
    if (index >= deformer_handle_layout().count) return {};
    // A graph-driven Envelope keys its Surface Pin placements (or offers no keys).
    if (const auto graph = envelope_graph_handle_addresses(owner, handle)) return *graph;
    using Kind = core::DeformerKind;
    switch (deformer->kind) {
      case Kind::bend: case Kind::twist:
        properties = {core::kBendStrength}; break;
      case Kind::wave:
        properties = {index == 0 ? core::kDeformerAmplitude : core::kDeformerFrequency}; break;
      case Kind::taper:
        properties = {core::kDeformerAmount}; break;
      case Kind::envelope:
        properties = {core::kEnvelopeCornerProperties[index * 2],
                      core::kEnvelopeCornerProperties[index * 2 + 1]}; break;
      case Kind::perspective:
        properties = {index == 0 ? core::kPerspectiveHorizontal : core::kPerspectiveVertical}; break;
      case Kind::noise:
        if (index == 1) properties = {core::kScalarNoiseFrequency};
        else {
          properties = {core::kNoiseStrength};
          if (deformer->noise_direction_mode == core::NoiseDirection::angle)
            properties.push_back(core::kNoiseAngle);
        }
        break;
      case Kind::spline: case Kind::curl:
        properties = {index == 0 ? core::kBendStart : core::kBendEnd}; break;
      case Kind::bulge_pinch: case Kind::circle_inversion:
        if (index == 0) properties = {core::kRadialCenterX, core::kRadialCenterY};
        else properties = {index == 1 ? core::kRadialRadius : core::kRadialRotation};
        break;
      case Kind::mobius:
        properties = {core::kMobiusProperties[2], core::kMobiusProperties[3]}; break;
      default: break; // Grid Warp has its stable-knot menu; other kinds have no handles.
    }
  } else {
    const auto index = static_cast<unsigned>(handle) -
        static_cast<unsigned>(TransformHandle::primitive_parameter_0);
    if (index >= parameter_widgets_.size()) return {};
    if (const auto* distribution = point_distribution_intent(editor_.session.displayed_document(), owner)) {
      if (index >= point_distribution_handles(*distribution).count) return {};
      using Kind = core::ClonerDistribution;
      switch (distribution->cloner_distribution) {
        case Kind::grid:
          if (distribution->cloner_area_shape == core::ClonerAreaShape::none)
            properties = {core::kClonerGridSpacingX, core::kClonerGridSpacingY};
          else if (distribution->cloner_area_linked_radii) properties = {core::kClonerAreaWidth};
          else if (index == 0) properties = {core::kClonerAreaWidth, core::kClonerAreaHeight};
          else properties = {index == 1 ? core::kClonerAreaWidth : core::kClonerAreaHeight};
          break;
        case Kind::radial: {
          const auto radial_index = index +
              (distribution->cloner_radial_pattern == core::ClonerRadialPattern::spiral && index >= 2 ? 1u : 0u);
          if (radial_index == 1 || radial_index == 2)
            properties = {radial_index == 1 ? core::kClonerRadialStartAngle : core::kClonerRadialEndAngle};
          else if (distribution->cloner_radial_linked_radii)
            properties = {core::kClonerRadialRadius};
          else if (index == 0)
            properties = {core::kClonerRadialRadius, core::kClonerRadialRadiusY};
          else properties = {radial_index == 3 ? core::kClonerRadialRadius : core::kClonerRadialRadiusY};
          break;
        }
        case Kind::path: case Kind::point_cloud: break;
      }
    } else if (const auto* primitive = editor_.session.displayed_document().find_primitive(owner))
      properties = primitive_handle_properties(primitive->kind, index);
  }
  std::vector<core::AnimationPropertyAddress> addresses;
  for (const auto property : properties) addresses.push_back({owner, std::string(property)});
  return addresses;
}

bool ProductCanvas::key_parameter_handle(TransformHandle handle) {
  const auto addresses = parameter_handle_animation_addresses(handle);
  if (addresses.empty()) return false;
  const auto result = editor_.timeline.component_animation_command(addresses, core::ComponentKeyCommand::set);
  if (result.ok) { submit_scene_and_overlays(); changed_(); }
  else failed_(QString::fromStdString(result.message));
  return true;
}

bool ProductCanvas::show_parameter_handle_animation_menu(QPointF view, QPoint global) {
  auto addresses = spring_target_animation_addresses(view);
  const bool spring = !addresses.empty();
  auto handle = spring ? std::optional<TransformHandle>{} : hit_transform_handle(view);
  // Right-clicking inside a Transform box keeps the canvas menu; its handles have this menu.
  if (handle == TransformHandle::transform_box_move) handle.reset();
  if (!spring && !handle) return false;
  if (!spring) addresses = parameter_handle_animation_addresses(*handle);
  if (addresses.empty()) return false;
  const bool perspective = handle && *handle >= TransformHandle::perspective_0 && *handle <= TransformHandle::perspective_8;
  if (perspective && !select_perspective_handle_owner()) return true;
  const auto owner = addresses.front().owner;
  const auto selected_owner = editor_.session.selection().primary;
  const auto effect = handle && is_effect_handle(*handle) && (effect_handle_layout().center || effect_handle_layout().corner_pin)
      ? editor_.session.selected_effect() : std::optional<core::EffectSelection>{};
  const bool radial = effect && effect_handle_layout().effect.type == core::EffectType::radial_blur;
  const bool lens = effect && effect_handle_layout().effect.type == core::EffectType::lens_distortion;
  const bool swirl = effect && effect_handle_layout().effect.type == core::EffectType::swirl;
  const bool recursive = effect && effect_handle_layout().effect.type == core::EffectType::recursive_repeat;
  const bool speed = effect && effect_handle_layout().effect.type == core::EffectType::speed_lines;
  const bool second = handle && *handle == TransformHandle::effect_radius;
  const bool pivot = handle && *handle == TransformHandle::pivot;
  const bool graph_handle = handle && is_graph_node_handle(*handle);
  const bool box = handle && is_transform_box_handle(*handle);
  const auto box_part = box ? static_cast<TransformBoxPart>(transform_box_part_index(*handle)) : TransformBoxPart::move;
  const auto graph_field = editor_.node_graphs.graph_viewport_field();
  const auto graph_node = graph_field ? std::optional{editor_.node_graphs.graph_viewport_preview()->node} : std::nullopt;
  const auto* field = graph_field ? graph_field->document->find_field(graph_field->target) : editor_.session.displayed_document().find_field(owner);
  const auto* deformer = editor_.session.displayed_document().find_bend(owner);
  const auto* distribution = point_distribution_intent(editor_.session.displayed_document(), owner);
  const bool editable = std::ranges::all_of(addresses, [this](const auto& address) {
    return core::animation_component_editable(editor_.session.document(), address);
  });
  // Reuse the canvas numeric controls' per-kind defaults, including the
  // nonuniform defaults of procedural primitives. No sampled value is a default.
  std::vector<core::PropertyEdit> defaults;
  if (graph_handle || box) {
    // Reset restores the node kind's defaults (reset_graph_node_handle, reset_transform_box_handle).
  } else if (spring) {
    const auto target = core::PhysicsConstraintIntent{}.target.position;
    defaults = {{std::string(core::kConstraintNumbers[0]), target.x},
                {std::string(core::kConstraintNumbers[1]), target.y}};
  } else if (perspective) {
    const core::PerspectiveIntent intent;
    for (const auto& address : addresses)
      if (const auto* number = core::perspective_number(address.property))
        defaults.push_back({address.property, intent.*(number->member)});
  } else if (!pivot && field) {
    const core::FieldIntent intent;
    for (const auto& address : addresses) {
      std::string_view property = address.property;
      if (graph_field) for (const auto leaf : {core::kTransformPositionX, core::kTransformPositionY,
          core::kTransformRotation, core::kFieldSizeX, core::kFieldSizeY}) {
        const auto mapped = editor_.node_graphs.graph_viewport_property_address(leaf);
        if (mapped && *mapped == address) { property = leaf; break; }
      }
      std::optional<double> value;
      if (property == core::kTransformPositionX) value = intent.transform.position.x;
      else if (property == core::kTransformPositionY) value = intent.transform.position.y;
      else if (property == core::kTransformRotation) value = intent.transform.rotation;
      else if (property == core::kFieldSizeX) value = intent.size.x;
      else if (property == core::kFieldSizeY) value = intent.size.y;
      if (value) defaults.push_back({std::string(property), *value});
    }
  } else if (!pivot && deformer && envelope_graph_written(owner)) {
    // A Surface Pin's placement resets onto the surface's own corner (reset_envelope_graph_handle).
    for (const auto& address : addresses) defaults.push_back({address.property, 0.0});
  } else if (!pivot && deformer) {
    core::BendIntent intent; intent.kind = deformer->kind;
    for (const auto& address : addresses) {
      std::optional<double> value;
      if (const auto base = core::procedural_animation_base(intent, address.property))
        if (const auto* number = std::get_if<double>(&*base)) value = *number;
      const auto scalar = [&](double number, double, double) { value = number; return true; };
      core::visit_mobius_parameter(intent, address.property, scalar);
      core::visit_radial_parameter(intent, address.property, scalar);
      if (value) defaults.push_back({address.property, *value});
    }
  } else if (!pivot && distribution) {
    const bool points = editor_.session.document().find_point_generator(owner) != nullptr;
    for (const auto& address : addresses)
      if (const auto value = cloner_default_value(address.property, points);
          value && std::holds_alternative<double>(*value))
        defaults.push_back({address.property, std::get<double>(*value)});
  } else if (!pivot) {
    const auto* primitive = editor_.session.displayed_document().find_primitive(owner);
    for (const auto& address : addresses) for (std::size_t i = 0; i < parameter_widgets_.size(); ++i) {
      const auto property = primitive ? primitive_parameter_property(primitive->kind, i)
          : std::nullopt;
      if (property == address.property) {
        const auto* field = static_cast<ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[i]);
        defaults.push_back({address.property, field->defaultValue()});
        break;
      }
    }
  }
  QMenu menu(this); menu.setObjectName(QStringLiteral("parameterHandleMenu"));
  const auto label = box ? (transform_box_resizes(box_part) ? QStringLiteral("Transform Scale")
          : box_part == TransformBoxPart::rotate ? QStringLiteral("Transform Rotation")
          : box_part == TransformBoxPart::pivot ? QStringLiteral("Transform Pivot") : QStringLiteral("Transform Position"))
      : graph_handle ? QStringLiteral("Graph Node Parameter") : spring ? QStringLiteral("Spring Target") : perspective ? QString::fromStdString(perspective_handles()[
      static_cast<unsigned>(*handle) - static_cast<unsigned>(TransformHandle::perspective_0)].label)
      : recursive ? (second ? QStringLiteral("Pole B") : QStringLiteral("Pole A"))
      : speed ? (second ? QStringLiteral("Speed Lines Clear Zone") : QStringLiteral("Speed Lines Center"))
      : swirl ? (*handle == TransformHandle::effect_strength ? QStringLiteral("Swirl Strength") : second ? QStringLiteral("Swirl Distance") : QStringLiteral("Swirl Center"))
      : effect ? (is_spectral_handle(*handle) ? QStringLiteral("Spectral Light") : is_corner_pin_handle(*handle) ? QStringLiteral("Corner Pin Handle") : lens ? QStringLiteral("Lens Distortion Center") : radial ? QStringLiteral("Radial Blur Center") : QStringLiteral("Kaleidoscope Center"))
      : pivot ? QStringLiteral("Pivot") : field
      ? QStringLiteral("Field Parameter") : deformer
      ? QStringLiteral("Deformer Parameter") : distribution
      ? QStringLiteral("Point Distribution Parameter") : QStringLiteral("Primitive Parameter");
  auto* status = new QLabel(label, &menu);
  status->setObjectName(QStringLiteral("parameterHandleAnimationState"));
  auto* row = new QWidgetAction(&menu); row->setDefaultWidget(status); menu.addAction(row);
  const auto changed = [this] { submit_scene_and_overlays(); changed_(); };
  if (perspective) changed();
  auto* binding = bind_authored_key(editor_, {.animatable = true, .label = status->text(),
      .addresses = [addresses] { return addresses; }, .compound = addresses.size() > 1},
      changed, failed_, status, &menu);
  binding->refresh();
  status->setText(status->text() + QStringLiteral(" · ") + status->property("animationState").toString());
  const auto command = [&](const char* name, QString label, core::ComponentKeyCommand kind) {
    auto* action = menu.addAction(label); action->setObjectName(QString::fromLatin1(name));
    action->setEnabled(editable);
    connect(action, &QAction::triggered, this, [this, addresses, kind, changed] {
      ui::run_field_menu_command(this, this, [this, addresses, kind, changed] {
        const auto result = editor_.timeline.component_animation_command(addresses, kind);
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
      });
    });
  };
  command("parameterHandleSetKey", QStringLiteral("Set Keyframe"), core::ComponentKeyCommand::set);
  command("parameterHandleClearKey", QStringLiteral("Clear Keyframe at Current Frame"), core::ComponentKeyCommand::clear_key);
  command("parameterHandleClearTrack", QStringLiteral("Clear Animation Track"), core::ComponentKeyCommand::clear_track);
  auto* reset = menu.addAction(QStringLiteral("Reset to Default"));
  reset->setObjectName(QStringLiteral("parameterHandleReset"));
  reset->setEnabled(editable && (effect || pivot || graph_handle || box || defaults.size() == addresses.size()));
  connect(reset, &QAction::triggered, this, [this, owner, selected_owner, effect, handle, pivot, perspective, spring, graph_node, graph_handle, box, label, defaults, addresses, changed] {
    ui::run_field_menu_command(this, this, [this, owner, selected_owner, effect, handle, pivot, perspective, spring, graph_node, graph_handle, box, label, defaults, addresses, changed]() mutable {
      if (box) {
        if (parameter_handle_animation_addresses(*handle) != addresses) return;
        const auto result = reset_transform_box_handle(*handle);
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
        return;
      }
      if (graph_handle) {
        if (parameter_handle_animation_addresses(*handle) != addresses) return;
        const auto result = reset_graph_node_handle(*handle);
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
        return;
      }
      if (graph_node) {
        if (!editor_.node_graphs.graph_viewport_preview() || editor_.node_graphs.graph_viewport_preview()->node != *graph_node) return;
        auto result = editor_.session.begin_transaction("Reset Graph Field Parameter");
        if (result.ok) {
          result = editor_.node_graphs.stream_graph_viewport_properties(defaults);
          if (result.ok) result = editor_.session.commit_transaction();
          else (void)editor_.session.cancel_transaction();
        }
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
        return;
      }
      if (effect) {
        if (editor_.session.selection().primary != selected_owner || editor_.session.selected_effect() != effect) return;
        if (is_spectral_handle(*handle) && spectral_handle_addresses(*handle) != addresses) return;
        if (const auto graph = reset_corner_pin_graph_handle(*handle)) { if (graph->ok) changed(); else failed_(QString::fromStdString(graph->message)); return; }
        const auto properties = is_spectral_handle(*handle) ? spectral_handle_reset_properties(*handle) :
            effect_handle_reset_properties(effect_handle_layout().effect, *handle, effect_handle_layout().source_bounds);
        const auto result = editor_.effects.set_effect_properties({*effect}, properties, (QStringLiteral("Reset ") + label).toStdString());
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
        return;
      }
      if (editor_.session.selection().ordered != std::vector<core::Uuid>{perspective ? *selected_owner : owner}) return;
      if (spring) {
        auto result = editor_.session.begin_transaction("Reset Spring Target");
        if (result.ok) {
          for (const auto& edit : defaults) if (result.ok)
            result = editor_.physics.edit_constraint_property(edit.id, std::get<double>(edit.value));
          if (result.ok) result = editor_.session.commit_transaction();
          else (void)editor_.session.cancel_transaction();
        }
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
        return;
      }
      if (handle)
        if (const auto graph = reset_envelope_graph_handle(owner, *handle)) {
          if (graph->ok) changed(); else failed_(QString::fromStdString(graph->message));
          return;
        }
      if (pivot) {
        const auto* transform = editor_.session.displayed_document().transform_of(owner);
        if (!transform) return;
        const auto position = core::transform_point(core::affine_from(*transform), {});
        defaults = {{std::string(core::kTransformOriginX), 0.0},
                    {std::string(core::kTransformOriginY), 0.0},
                    {std::string(core::kTransformPositionX), position.x},
                    {std::string(core::kTransformPositionY), position.y}};
      }
      const auto result = editor_.properties.set_properties(defaults, (QStringLiteral("Reset ") + label).toStdString());
      if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
    });
  });
  menu.exec(global);
  return true;
}

}  // namespace vecto::ui::windows
