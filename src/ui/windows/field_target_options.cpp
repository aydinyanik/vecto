#include "field_target_options.hpp"
#include "effector_field_creation_catalog.hpp"
#include "hierarchy_audio_fx.hpp"
#include <QtCore/QHash>
#include <QtWidgets/QMenu>
#include "vecto/core/surface_material.hpp"
#include "vecto/core/field_parameter_targets.hpp"
#include "vecto/core/field_vector_targets.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/primitive_field_targets.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include "vecto/core/text_typography.hpp"

namespace vecto::ui::windows {

static std::vector<ModifierTargetOption> component_field_target_options(
    const core::Document& document, const core::Uuid& owner) {
  using namespace core;
  if(document.surface_materials.find_tag(owner))
    return {{"surface_material_tag."+owner.text()+".mapping.offset_u", "Position U", {"Mapping"}},
        {"surface_material_tag."+owner.text()+".mapping.offset_v", "Position V", {"Mapping"}},
        {"surface_material_tag."+owner.text()+".mapping.rotation", "Rotation", {"Mapping"}},
        {"surface_material_tag."+owner.text()+".mapping.scale_u", "Scale U", {"Mapping"}},
        {"surface_material_tag."+owner.text()+".mapping.scale_v", "Scale V", {"Mapping"}}};
  if (const auto effect = field_effect(document, owner)) {
    std::vector<ModifierTargetOption> targets;
    for (const auto& value : *document.effects.effect_entries(effect->definition, effect->effect)) if (value.id == owner)
    {
      for (const auto& target : effect_field_targets(value))
        targets.push_back({std::string(target.property), QString::fromUtf8(target.label.data(), qsizetype(target.label.size())), {}, target.property != "opacity"});
    }
    return targets;
  }
  // Audio effects expose their numeric parameters (Gain dB, Filter Cutoff/Resonance).
  if (const auto* effect = find_audio_effect(document, owner)) {
    std::vector<ModifierTargetOption> targets;
    for (const auto& spec : audio_fx_numbers(effect->kind))
      targets.push_back({std::string(spec.member), QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()))});
    return targets;
  }
  const auto option = [](std::string_view property, const char* label) {
    return ModifierTargetOption{std::string(property), QString::fromLatin1(label)};
  };
  if (const auto* field = document.find_field(owner); field && field->kind == FieldKind::time) {
    std::vector<ModifierTargetOption> targets;
    visit_time_field_parameters(field->time, field->time, [&](auto property, auto label, auto&, auto, auto, auto) {
      targets.push_back(option(property, label));
    });
    return targets;
  }
  if (const auto* field = document.find_field(owner); field && field_accepts_parameter_inputs(field->kind)) {
    std::vector<ModifierTargetOption> targets;
    for (const auto& spec : field_parameter_inputs(*field))
      targets.push_back({std::string(spec.property), QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()))});
    return targets;
  }
  if (const auto* group = document.find_group(owner); group && group->layout) {
    std::vector<ModifierTargetOption> targets;
    for (const auto& info : layout_field_targets()) targets.push_back({info.property,
        QString(info.property.starts_with("layout_item.") ? "Item · " : "Layout · ") + QString::fromStdString(info.label)});
    return targets;
  }
  if (const auto* effector = document.find_effector(owner)) {
    if (effector->kind == EffectorKind::delete_members) return {option("effector.influence", "Deletion influence")};
    if (effector->kind == EffectorKind::target) return {option("effector.rotation", "Rotation"),
        option("effector.opacity", "Opacity"), option("effector.value", "Value")};
    if (effector->kind == EffectorKind::spline) return {option("effector.position.x", "Position X"),
        option("effector.position.y", "Position Y"), option("effector.rotation", "Rotation")};
    std::vector<ModifierTargetOption> targets{
        option("effector.position.x", "Position X"), option("effector.position.y", "Position Y"),
        option("effector.rotation", "Rotation"), option("effector.scale.x", "Scale X"),
        option("effector.scale.y", "Scale Y"), option("effector.source_offset", "Source offset"),
        option("effector.time_offset", "Time offset"),
        option("effector.draw_order", "Draw order"),
        option("effector.opacity", "Opacity"), option("effector.value", "Value"),
        option("effector.hue", "Hue"), option("effector.saturation", "Saturation"), option("effector.lightness", "Lightness")};
    targets.push_back(option("effector.color", "Color"));
    if (effector->kind == EffectorKind::text) {
      for (const auto& spec : text_effector_properties()) if (!spec.typography.empty()) {
        QStringList groups{QStringLiteral("Text")};
        for (const auto& property : text_typography_properties()) if (property.id == spec.typography) {
          const auto section = property.group == TextTypographyGroup::spacing ? "Spacing" :
              property.group == TextTypographyGroup::paragraph ? "Paragraph" :
              property.group == TextTypographyGroup::advanced ? "Advanced" : "Character";
          groups = {QStringLiteral("Typography"), QString::fromLatin1(section)}; break;
        }
        if (spec.typography.starts_with("fill.") || spec.typography.starts_with("stroke.")) groups = {QStringLiteral("Appearance")};
        targets.push_back({spec.id, QString::fromStdString(spec.label), std::move(groups)});
      }
      targets.push_back({"effector.text.content.amount", "Character Replacement", {"Text"}});
      targets.push_back({"effector.text.reveal.progress", "Reveal", {"Text"}});
    }
    return targets;
  }
  const auto shape_targets = [](const std::vector<PrimitiveFieldTarget>& values) {
    std::vector<ModifierTargetOption> targets;
    // Counts, seeds and choices ignore a layer's Per Point setting.
    for (const auto& value : values)
      targets.push_back({std::string(value.property), QString::fromUtf8(value.label.data(), qsizetype(value.label.size())) +
                         (value.per_point ? QString{} : QStringLiteral(" (whole object)"))});
    return targets;
  };
  if (const auto* primitive = document.find_primitive(owner)) return shape_targets(primitive_field_targets(*primitive));
  // Text Content, size, tracking and colors (data-sources.md 9.5, 9.6).
  if (document.find_text(owner)) {
    std::vector<ModifierTargetOption> targets;
    for (const auto& target : kTextFieldTargets)
      targets.push_back({std::string(target.property), QString::fromUtf8(target.label.data(), qsizetype(target.label.size())),
                         {target.type == TextFieldTargetType::color ? QStringLiteral("Appearance") : QStringLiteral("Text")}});
    return targets;
  }
  // A graph Primitive, Bend or Modifier node's Field-aware settings (graph_node_fields.hpp, MAT-012).
  if (const auto* node = graph_field_node(document, owner)) return shape_targets(graph_node_field_targets(*node));
  // Gaussian Splat (gaussian-splats.md 8): sampled per splat centre on the GPU.
  if (const auto* image = document.raster.find_image(owner); image && image->splat)
    return {option("splat.opacity", "Opacity"), option("splat.size", "Splat Size"), option("splat.offset", "Offset")};
  // Image Source reads file names from a Data Source (data-sources.md 6.4).
  if (const auto* image = document.raster.find_image(owner); image && image_source_target(*image))
    return {option(std::string(kImageSource), "Image Source")};
  if (document.physics.find_physics_force(owner)) return {option("physics.force.influence", "Force influence")};
  if (const auto* group = document.find_group(owner); group && group->particles_3d)
    return {group->particles_3d->role == Particle3DRole::kill ? option("particles3d.kill_field", "Death rate")
                                                              : option("particles3d.condition_field", "Tested value")};
  if (const auto* c = document.physics.find_physics_constraint(owner)) {
    if (supports_motor(c->settings.kind) || c->settings.kind == ConstraintKind::target_spring)
      return {option(kConstraintDriveField, "Drive strength"), option(kConstraintBreakField, "Break strength")};
    return {option(kConstraintBreakField, "Break strength")};
  }
  // A deformer's targets (deformer_field_targets): the same list a graph Bend or Modifier node's
  // Field sockets offer (MAT-012).
  if (const auto* deformer = document.find_bend(owner)) {
    std::vector<ModifierTargetOption> targets;
    for (const auto& target : deformer_field_targets(*deformer))
      targets.push_back({std::string(target.property), QString::fromUtf8(target.label.data(), qsizetype(target.label.size()))});
    return targets;
  }
  const auto* modifier = document.find_generate_modifier(owner);
  if (!modifier || modifier->kind == GenerateModifierKind::cloner) return {};
  const auto extended = [&](std::vector<ModifierTargetOption> targets) {
    visit_generate_field_parameters(*modifier, *modifier,
        [&](auto id, auto name, const auto&, auto, auto, auto, auto) { targets.push_back(option(id, name)); });
    if (modifier->kind == GenerateModifierKind::trim)
      visit_trim_field_targets([&](auto id, auto name) { targets.push_back(option(id, name)); });
    return targets;
  };
  switch (modifier->kind) {
    case GenerateModifierKind::automata: return {option("automata.density", "Seed Density"),
        option("automata.probability", "Activity"), option("automata.bias", "State Bias")};
    case GenerateModifierKind::particle_system: return {option("particle.size", "Size"), option("particle.color", "Color"), option("particle.opacity", "Opacity")};
    case GenerateModifierKind::morph: return extended({});
    case GenerateModifierKind::trail: return extended({});
    case GenerateModifierKind::packing: return {option("packing.scale", "Scale"), option("packing.mask", "Mask")};
    case GenerateModifierKind::circle_packing: return {option("circle_packing.radius", "Radius"), option("circle_packing.mask", "Coverage")};
    case GenerateModifierKind::speed_lines: {
      std::vector<ModifierTargetOption> targets;
      for (const auto& p : speed_lines_properties())
        if (p.field_target && speed_lines_property_applies(modifier->speed_lines.lines, p.id, false))
          targets.push_back(option(p.id, std::string(p.label).c_str()));
      targets.push_back(option(kSpeedLinesPresence, "Presence"));
      targets.push_back(option(kSpeedLinesDensity, "Density"));
      targets.push_back(option(kSpeedLinesClearZone, "Clear Zone"));
      return targets;
    }
    case GenerateModifierKind::transform: {
      std::vector<ModifierTargetOption> targets;
#define VECTO_TRANSFORM_MODIFIER_OPTION(M, L, LOW, HIGH, D) \
      if (std::string_view{#M} != "scale_y" || !modifier->transform_modifier.uniform_scale) \
        targets.push_back(option("transform_modifier." #M, L));
      VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_OPTION)
#undef VECTO_TRANSFORM_MODIFIER_OPTION
      return targets;
    }
    default: {
      // The curve-sampling kinds (generate_field_targets): the list a graph Generate node's Field
      // sockets offer too (MAT-012).
      std::vector<ModifierTargetOption> targets;
      for (const auto& target : generate_field_targets(*modifier))
        targets.push_back({std::string(target.property), QString::fromUtf8(target.label.data(), qsizetype(target.label.size()))});
      return targets;
    }
  }
}

std::vector<ModifierTargetOption> field_target_options(const core::Document& document, const core::Uuid& owner) {
  const auto components = component_field_target_options(document, owner);
  std::vector<ModifierTargetOption> result;
  for (const auto& component : components) {
    if (auto vector = core::field_vector_component(component.property); vector && vector->x == component.property &&
        std::ranges::any_of(components, [&](const auto& option) { return option.property == vector->y; }))
      result.push_back({std::string(vector->property), QString::fromUtf8(vector->label.data(), qsizetype(vector->label.size()))});
    result.push_back(component);
  }
  for (auto& option : result) {
    if (!option.groups.empty()) continue;
    auto vector = core::field_vector_target(option.property);
    if (!vector) vector = core::field_vector_component(option.property);
    QString family;
    if (vector) { family = QString::fromUtf8(vector->label.data(), qsizetype(vector->label.size())); family.remove(" XY"); }
    if (option.property.starts_with("layout.") || option.property.starts_with("layout_item.")) {
      option.groups = {option.property.starts_with("layout_item.") ? QStringLiteral("Item") : QStringLiteral("Layout")};
      if (vector) option.groups.push_back(family.section(QStringLiteral(" · "), -1));
      else {
        const auto key = std::string_view(option.property).substr(option.property.find('.') + 1);
        option.groups.push_back(key.starts_with("padding_") || key.ends_with("gap") ? "Spacing" :
            key.find("align") != key.npos || key.starts_with("anchor_") ? "Alignment" :
            key.starts_with("column") || key.starts_with("row") ? "Grid" : "Sizing and Arrangement");
      }
    } else if (vector) option.groups = {family};
    else if (option.property == "effector.opacity" || option.property == "effector.value" ||
             option.property == "effector.hue" || option.property == "effector.saturation" ||
             option.property == "effector.lightness" || option.property == "effector.color") option.groups = {QStringLiteral("Appearance")};
    else if (option.property.starts_with("noise.")) option.groups = {QStringLiteral("Noise")};
  }
  // Constraint tag Strength: an explicit target, never part of an all-attributes layer.
  if (const auto* stack = document.object_constraints.find(owner))
    for (const auto& tag : stack->tags) {
      if (tag.kind == core::ObjectConstraintKind::poses) continue;  // the pose blend is not Field-aware
      const auto name = tag.name.empty() ? std::string(core::object_constraint_kind_label(tag.kind)) : tag.name;
      result.push_back({core::constraint_tag_address(tag.id, core::kConstraintStrength),
                        QString::fromStdString(name) + QStringLiteral(" · Strength"), {QStringLiteral("Constraints")}, false});
    }
  return result;
}

void add_field_creation_actions(QMenu& menu, const std::function<bool(core::FieldKind)>& accepts,
                                std::function<void(core::FieldKind)> create) {
  QHash<QString, QMenu*> categories;
  for (const auto& entry : kFieldCreationCatalog) {
    if (!accepts(entry.kind)) continue;
    const auto title = QString::fromLatin1(entry.category);
    auto*& category = categories[title];
    if (!category) category = menu.addMenu(title);
    auto* action = category->addAction(QString::fromLatin1(entry.name));
    QObject::connect(action, &QAction::triggered, &menu, [create, kind = entry.kind] { create(kind); });
  }
}

}  // namespace vecto::ui::windows
