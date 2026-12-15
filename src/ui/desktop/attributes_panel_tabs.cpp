#include "vecto/core/field_parameter_targets.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/object_capabilities.hpp"
#include "attributes_panel.hpp"
#include "../windows/custom_property_controls.hpp"
#include "../windows/node_graph_node_attributes.hpp"
#include "../windows/material_controls.hpp"
#include "../windows/audio_fx_controls.hpp"
#include "vecto/core/image_commands.hpp"
#include "../windows/product_canvas_path_tracer.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include "../windows/ui_icons.hpp"
#include "../windows/attribute_help.hpp"

#include "attributes_panel_includes.hpp"

namespace vecto_desktop {

using namespace vecto::ui::windows;

namespace {
bool has_asset_interface(const vecto::core::Document& document, const vecto::core::Uuid& owner) {
  const auto* record = document.custom_properties.of(owner);
  return record && (!record->presets.empty() || std::ranges::any_of(record->properties, [](const auto& property) { return property.asset_interface; }) ||
      std::ranges::any_of(record->groups, [](const auto& group) { return group.asset_interface; }));
}
// 3D primitives, shadow catchers and area lights are 3D objects in their own right:
// a selection made only of them keeps its 3D settings on the Object tab, with no 3D
// tab (solids-3d.md 4). 3D Layer settings stay on the 3D tab.
bool real_3d_object(const vecto::core::Document& document, const vecto::core::Uuid& id) {
  if (document.layers_3d.find(id)) return false;
  const auto* primitive = document.find_primitive(id);
  return (primitive && primitive->kind == vecto::core::PrimitiveKind::parametric_3d) ||
         document.planes.plane(id) != nullptr || document.area_lights.area_light(id) != nullptr;
}
bool real_3d_selection(const vecto::core::Document& document, const std::vector<vecto::core::Uuid>& selected) {
  return !selected.empty() &&
         std::ranges::all_of(selected, [&](const auto& id) { return real_3d_object(document, id); });
}
QStringView tab_icon(const QString& label) {
  if (label == QStringLiteral("Basic")) return u"settings";
  if (label == QStringLiteral("Transform")) return u"move";
  if (label == QStringLiteral("Appearance")) return u"palette";
  if (label == QStringLiteral("Custom")) return u"sliders-horizontal";
  if (label == QStringLiteral("Fields")) return u"field-mask";
  if (label == QStringLiteral("Output")) return u"arrow-right-from-line";
  if (label == QStringLiteral("Character")) return u"person-standing";
  return {};
}
QString tab_tooltip(const QString& label) {
  if (label == QStringLiteral("Basic")) return QStringLiteral("Basic — Edit the object's name, visibility and protection.");
  if (label == QStringLiteral("Transform")) return QStringLiteral("Transform — Edit position, rotation, scale and origin.");
  if (label == QStringLiteral("Appearance")) return QStringLiteral("Appearance — Edit fills, strokes and visual effects.");
  if (label == QStringLiteral("Custom")) return QStringLiteral("Custom — Edit controls added to the selected objects, or design their interface.");
  if (label == QStringLiteral("Asset")) return QStringLiteral("Asset — Adjust the preset's exposed controls.");
  if (label == QStringLiteral("Fields")) return QStringLiteral("Fields — Combine masks to control where and how strongly the effect applies.");
  if (label == QStringLiteral("Output")) return QStringLiteral("Output — Configure how the selected objects produce geometry.");
  if (label == QStringLiteral("Mapping")) return QStringLiteral("Mapping — Place the texture on the surface: projection, wrapping, offset, scale and rotation.");
  if (label == QStringLiteral("Character")) return QStringLiteral("Character — Define the character's chains, make its Actions and set up Game Export.");
  if (label == QStringLiteral("Export")) return QStringLiteral("Export — Choose what File > Export 3D Layer writes to Alembic, then export.");
  if (label == QStringLiteral("Timing")) return QStringLiteral("Timing — Play a numbered image series as an animation: which files play, how fast and how often.");
  return label;
}
}  // namespace

void AttributesPanel::setup_attribute_tab_chrome() {
  attributes_->setUsesScrollButtons(true);
  attributes_->tabBar()->setExpanding(false);
  attributes_->setElideMode(Qt::ElideNone);
  attributes_->setIconSize(QSize(18, 18));
  bind_attribute_help(attributes_->tabBar(), QStringLiteral("inspector.tabs"));
}

void AttributesPanel::open_custom_controls() {
  if (materials_ && materials_->active()) {
    materials_->clear_selection();
    configure_attribute_tabs();
  }
  attributes_->setCurrentWidget(custom_scroll_);
  links_.activate_dock(QStringLiteral("attributes"));
}

void AttributesPanel::edit_asset_interface() {
  if (materials_ && materials_->active()) { materials_->clear_selection(); configure_attribute_tabs(); }
  attributes_->setCurrentWidget(asset_scroll_);
  links_.activate_dock(QStringLiteral("attributes"));
  if (asset_controls_) asset_controls_->edit_interface();
}

void AttributesPanel::refresh_attribute_tab_icons() {
  for (int i = 0; i < attributes_->count(); ++i) {
    const QString label = attributes_->tabBar()->tabData(i).toString();
    const auto icon = tab_icon(label);
    attributes_->setTabIcon(i, icon.isEmpty() ? QIcon{} : ui_icon(icon, QSize(18, 18)));
    attributes_->setTabText(i, icon.isEmpty() ? label : QString{});
    attributes_->tabBar()->setAccessibleTabName(i, label);
    attributes_->setTabToolTip(i, tab_tooltip(label));
  }
}

std::string AttributesPanel::attribute_context_key() const {
  if(materials_ && materials_->active())return "surface-material";
  if (!editor_.images.selected_audio_fx().empty())
    return editor_.images.selected_audio_fx().front().effect.empty() ? "audio-fx-tag" : "audio-fx-effect";
  if (editor_.point_tags.active_point_selection_tag()) return "point-selection-tag";
  if (!editor_.constraints.selected_tags().empty()) return "constraint-tag";
  if (attribute_graph_nodes(editor_)) return "graph-node";
  if (editor_.session.selected_effect()) return "appearance-effect";
  if (links_.focused_style()) return "appearance-style";
  if (editor_.timeline.timeline_selection().layer) return "animation-layer";
  if (!editor_.timeline.timeline_selection().clips.empty()) return "animation-clip";
  if (editor_.timeline.timeline_selection().inspect_tracks && !editor_.timeline.timeline_selection().tracks.empty()) return "animation-track";
  if (!editor_.session.inspected_selection().primary) return "artboard";
  const auto& id = *editor_.session.inspected_selection().primary;
  if (has_asset_interface(editor_.session.document(), id)) return "asset/" + id.text();
  if (editor_.session.document().motion_tracking.find(id)) return "motion-tracker";
  if (editor_.session.document().raster.find_image(id)) return "image";
  if (editor_.session.document().find_text(id)) return "text";
  if (editor_.session.document().layers_3d.find(id)) return "layer-3d";
  if (CharacterPage::available(editor_)) return "character";
  if (const auto* group = editor_.session.document().find_group(id))
    return group->selection_object ? "selection-object" : group->camera ? "camera" : group->bone ? "bone" : group->perspective ? "perspective/" + std::to_string(static_cast<int>(group->perspective->role)) :
        group->layout ? "layout" : group->filter_layer ? "filter-layer" : group->pattern ? "pattern" : "group";
  if (editor_.session.document().find_instance(id)) return "instance";
  if (editor_.session.document().physics.find_physics_force(id)) return "force";
  if (editor_.session.document().physics.find_physics_constraint(id)) return "physics-constraint";
  if (const auto* deformer = editor_.session.document().find_bend(id))
    return "deformer/" + std::to_string(static_cast<int>(deformer->kind));
  if (editor_.session.document().find_boolean(id)) return "boolean";
  if (editor_.session.document().find_blend(id)) return "blend";
  if (const auto* generate = editor_.session.document().find_generate_modifier(id))
    return "generate/" + std::to_string(static_cast<int>(generate->kind));
  if (const auto* primitive = editor_.session.document().find_primitive(id))
    return "primitive/" + std::to_string(static_cast<int>(primitive->kind));
  if (editor_.session.document().find_path(id)) return "path";
  if (editor_.session.document().splines_3d.find(id)) return "spline-3d";
  if (editor_.session.document().find_point_generator(id)) return "point-generator";
  if (editor_.session.document().find_point_cloud(id)) return "point-cloud";
  if (editor_.session.document().raster.find_paint_layer(id)) return "paint-layer";
  if (const auto* effector = editor_.session.document().find_effector(id))
    return "effector/" + std::to_string(static_cast<int>(effector->kind));
  if (const auto* field = editor_.session.document().find_field(id))
    return "field/" + std::to_string(static_cast<int>(field->kind));
  if (editor_.session.document().masks.find(id)) return "mask";
  return "object";
}

AttributeTabId AttributesPanel::current_attribute_tab() const noexcept {
  const auto* current = attributes_->currentWidget();
  // Pages not built yet are null and must not match an empty tab widget.
  if (!current) return AttributeTabId::object;
  if (current == slice001_controls_ || current == constraint_tag_basic_scroll_) return AttributeTabId::basic;
  if(materials_ && current==materials_->basic())return AttributeTabId::basic;
  if(constraint_tag_controls_ && current==constraint_tag_controls_->mapping_page())return AttributeTabId::remap;
  if (current == transform_attributes_) return AttributeTabId::transform;
  if (current == custom_scroll_) return AttributeTabId::custom;
  if (current == asset_scroll_) return AttributeTabId::asset;
  if (current == audio_fx_controls_) return AttributeTabId::audio_fx;
  if (current == audio_fields_) return AttributeTabId::fields;
  if (current == curve_probes_scroll_) return AttributeTabId::curve_probes;
  if (current == layout_attributes_) return AttributeTabId::layout;
  if (current && current == character_scroll_) return AttributeTabId::character;
  if (current == appearance_attributes_)
    return attribute_context_key_ == "appearance-effect" || attribute_context_key_ == "appearance-style"
        ? AttributeTabId::object : AttributeTabId::appearance;
  if (current == appearance_attributes_->effect_compositing_page()) return AttributeTabId::compositing;
  if (current == appearance_attributes_->effect_fields_page()) return AttributeTabId::fields;
  if (current == appearance_attributes_->effect_mask_page()) return AttributeTabId::mask;
  if (current == field_remap_controls_) return AttributeTabId::remap;
  if (current == generate_output_attributes_) return AttributeTabId::output;
  if (current == modifier_input_scroll_) return AttributeTabId::input;
  if (current == effector_attributes_) return AttributeTabId::effectors;
  if (current == field_attributes_) return AttributeTabId::fields;
  if (graph_node_attributes_ && current == graph_node_attributes_->fieldsList()) return AttributeTabId::fields;
  if (graph_node_attributes_ && current == graph_node_attributes_->mappingPage()) return AttributeTabId::remap;
  if (graph_node_attributes_ && current == graph_node_attributes_->timingPage()) return AttributeTabId::timing;
  if (current == automata_attributes_) return AttributeTabId::simulation;
  if (current && current == particle_appearance_scroll_) return AttributeTabId::particle_appearance;
  if (current && current == particle_render_scroll_) return AttributeTabId::particle_render;
  if((cloner_attributes_&&current==cloner_attributes_->sources_page())||current==instance_object_page_)return AttributeTabId::sources;
  if((cloner_attributes_&&current==cloner_attributes_->child_transforms_page())||(point_generator_attributes_&&current==point_generator_attributes_->child_transforms_page()))return AttributeTabId::child_transforms;
  if((cloner_attributes_&&current==cloner_attributes_->display_page())||(point_generator_attributes_&&current==point_generator_attributes_->display_page()))return AttributeTabId::display;
  if (current == artboard_controls_->color_page()) return AttributeTabId::color;
  if (current == physics_attributes_scroll_ || current == artboard_controls_->physics_page())
    return AttributeTabId::physics;
  if (current == node_fx_attributes_scroll_) return AttributeTabId::nodes;
  if (current == solid_attributes_scroll_) return AttributeTabId::solid;
  if (current && current == layer_3d_export_scroll_) return AttributeTabId::layer_3d_export;
  return AttributeTabId::object;
}

void AttributesPanel::remember_attribute_tab() {
  if (configuring_attribute_tabs_ || attribute_context_key_.empty() ||
      attributes_->currentIndex() < 0) return;
  attribute_tab_memory_[attribute_context_key_] = current_attribute_tab();
}

void AttributesPanel::remember_attribute_folds() {
  if (attribute_context_key_.empty()) return;
  auto& remembered = attribute_fold_memory_[attribute_context_key_];
  for (auto* section : CollapsibleAttributeSection::live()) {
    if (section->isVisible() && attributes_->isAncestorOf(section))
      remembered[section->sectionKey().toStdString()] = section->expanded();
  }
}

void AttributesPanel::restore_attribute_folds(const std::string& context) {
  const auto remembered = attribute_fold_memory_.find(context);
  for (auto* section : CollapsibleAttributeSection::live()) {
    if (!attributes_->isAncestorOf(section)) continue;
    bool expanded = section->defaultExpanded();
    if (remembered != attribute_fold_memory_.end()) {
      const auto value = remembered->second.find(section->sectionKey().toStdString());
      if (value != remembered->second.end()) expanded = value->second;
    }
    section->setExpanded(expanded);
  }
}

void AttributesPanel::select_object_attribute_editor() {
  QWidget* page = generic_object_page_;
  if (!editor_.session.inspected_selection().primary) {
    // A Material graph's nodes (shader-graph.md 10.2) are selected without an object.
    page = attribute_graph_nodes(editor_) ? graph_node_scroll() : artboard_object_page_;
  } else {
    const auto& id = *editor_.session.inspected_selection().primary;
    if (editor_.session.document().motion_tracking.find(id)) { object_attributes_->setCurrentWidget(tracking_page()); return; }
#ifdef VECTO_ALEMBIC
    if (const auto* group = editor_.session.document().find_group(id); group && (group->alembic || group->alembic_proxy)) {
      object_attributes_->setCurrentWidget(alembic_controls_); alembic_controls_->refresh(); return;
    }
#endif
#ifdef VECTO_LINKED_IMAGES
    // A selected constraint tag of footage (Stabilize) shows the tag's page, not the image's.
    if (editor_.session.document().raster.find_image(id) && editor_.constraints.selected_tags().empty()) {
      object_attributes_->setCurrentWidget(image_controls_);
      return;
    }
#endif
    if (!editor_.constraints.selected_tags().empty()) page = constraint_tag_scroll();
    else if (attribute_graph_nodes(editor_)) page = graph_node_scroll();
    else if (editor_.point_tags.active_point_selection_tag()) page = point_tag_scroll();
    else if (real_3d_selection(editor_.session.document(), editor_.session.inspected_selection().ordered))
      page = solid_object_page();
    else if (editor_.session.document().physics.find_physics_force(id) ||
             editor_.session.document().physics.find_physics_constraint(id)) page = simulation_object_page();
    else if (editor_.session.document().find_text(id)) page = text_object_page();
    else if (const auto* group = editor_.session.document().find_group(id); group && group->composition) page = composition_object_page();
    else if (editor_.session.document().find_bend(id)) page = bend_object_page();
    else if (editor_.session.document().find_boolean(id)) page = boolean_object_page();
    else if (const auto* generate = editor_.session.document().find_generate_modifier(id))
      page = vecto::core::clones_child_sources(generate->kind)
          ? cloner_object_page() : generate_object_page();
    else if (editor_.session.document().find_effector(id)) page = effector_object_page();
    else if (editor_.session.document().find_field(id)) page = field_object_page();
    else if (editor_.session.document().masks.find(id)) page = mask_object_page();
    else if (editor_.session.document().find_point_generator(id)) page = point_generator_scroll();
    else if (editor_.session.document().find_point_cloud(id)) page = point_cloud_object_page();
    else if (editor_.session.document().raster.find_paint_layer(id)) page = paint_layer_object_page();
    else if (vecto::core::scanned_drawing_layer(editor_.session.document(), id)) page = scan_object_page();
    else if (vecto::core::null_display_of(editor_.session.document(), id)) page = null_object_page();
  }
  if (object_attributes_->currentWidget() != page)
    object_attributes_->setCurrentWidget(page);
}

void AttributesPanel::configure_attribute_tabs() {
  const std::string context = attribute_context_key();
  const bool context_changed = context != attribute_context_key_;
  if (context_changed) remember_attribute_folds();
  appearance_attributes_->set_style_scope(links_.focused_style());
  select_object_attribute_editor();
  const bool node_selected = editor_.session.inspected_selection().primary.has_value();
  const bool selection_only = node_selected && std::ranges::all_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    return vecto::core::selection_object(editor_.session.document(), id) != nullptr;
  });
  const bool audio_only = node_selected && std::ranges::all_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* image = editor_.session.document().raster.find_image(id);
    return image && vecto::core::is_editorial_audio(*image);
  });
  const auto* selected_generate=node_selected?editor_.session.document().find_generate_modifier(*editor_.session.inspected_selection().primary):nullptr;
  // Circle Packer paints with its sources; Speed Lines paint with Color/Paper and Effectors.
  const bool source_appearance = selected_generate && (selected_generate->kind == vecto::core::GenerateModifierKind::circle_packing ||
      selected_generate->kind == vecto::core::GenerateModifierKind::speed_lines);
  const bool appearance_available = !source_appearance && (editor_.session.selected_effect().has_value() ||
      std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
        return Slice005Controls::editable_appearance(editor_.session.document(), id);
      }));

  struct Tab final {
    AttributeTabId id;
    QWidget* page;
    QString label;
  };
  std::vector<Tab> available;
  const bool asset_selected = node_selected && std::ranges::all_of(editor_.session.inspected_selection().ordered,
      [&](const auto& id) { return has_asset_interface(editor_.session.document(), id); });

  if (node_selected) {
    available.push_back({AttributeTabId::basic, slice001_controls_, QStringLiteral("Basic")});
    if (!audio_only && !selection_only) available.push_back({AttributeTabId::transform, transform_attributes_,
                         QStringLiteral("Transform")});
  }
  const bool cloner_selected=selected_generate&&vecto::core::clones_child_sources(selected_generate->kind);
  const bool point_selected=node_selected&&editor_.session.document().find_point_generator(*editor_.session.inspected_selection().primary);
  const bool own_layout = node_selected && vecto::core::layout_of(editor_.session.document(), *editor_.session.inspected_selection().primary);
  // A Repeat Step has no settings: its order under Repeat picks the iterations it runs.
  const bool step_selected = selected_generate && selected_generate->kind == vecto::core::GenerateModifierKind::repeat_step;
  // 3D particles name the Object tab after its content and add their own pages.
  const auto* particle_group = node_selected ? editor_.session.document().find_group(*editor_.session.inspected_selection().primary) : nullptr;
  const auto particle_role = particle_group && particle_group->particles_3d ? std::optional{particle_group->particles_3d->role} : std::nullopt;
  // A character's Definition, Actions and Game Export have their own tab ahead of the Null's Object tab.
  const bool character_selected = node_selected && object_attributes_->currentWidget() == null_object_page_ &&
      CharacterPage::available(editor_);
  if (character_selected) available.push_back({AttributeTabId::character, character_scroll(), QStringLiteral("Character")});
  if (!own_layout && !step_selected) available.push_back({AttributeTabId::object, object_attributes_,
      cloner_selected||point_selected?QStringLiteral("Distribution"):
      particle_role == vecto::core::Particle3DRole::system ? QStringLiteral("Simulation") :
      particle_role == vecto::core::Particle3DRole::emitter ? QStringLiteral("Emitter") :
      particle_role == vecto::core::Particle3DRole::collide ? QStringLiteral("Collide") :
      particle_role == vecto::core::Particle3DRole::speed ? QStringLiteral("Speed") :
      particle_role == vecto::core::Particle3DRole::kill ? QStringLiteral("Kill") :
      particle_role == vecto::core::Particle3DRole::spin ? QStringLiteral("Spin") :
      particle_role == vecto::core::Particle3DRole::align ? QStringLiteral("Align") :
      particle_role == vecto::core::Particle3DRole::follow ? QStringLiteral("Follow Path") :
      particle_role == vecto::core::Particle3DRole::sprite ? QStringLiteral("Sprite") :
      particle_role == vecto::core::Particle3DRole::trail ? QStringLiteral("Trail") :
      particle_role == vecto::core::Particle3DRole::repel ? QStringLiteral("Repel") :
      particle_role == vecto::core::Particle3DRole::flock ? QStringLiteral("Flock") :
      particle_role == vecto::core::Particle3DRole::condition ? QStringLiteral("Condition") :
      particle_role == vecto::core::Particle3DRole::change_group ? QStringLiteral("Change Group") :
      particle_role == vecto::core::Particle3DRole::grid_flow ? QStringLiteral("Grid Flow") :
      particle_role == vecto::core::Particle3DRole::avoid ? QStringLiteral("Avoid") :
      particle_role == vecto::core::Particle3DRole::surface_follow ? QStringLiteral("Follow Surface") :
      particle_role == vecto::core::Particle3DRole::form ? QStringLiteral("Form") :
      particle_role == vecto::core::Particle3DRole::connect ? QStringLiteral("Connect") :
      particle_role == vecto::core::Particle3DRole::kaleidoscope ? QStringLiteral("Kaleidoscope") : QStringLiteral("Object")});
  if (particle_role && vecto::core::particle_3d_has_appearance(*particle_role))
    available.push_back({AttributeTabId::particle_appearance, particle_appearance_scroll(), QStringLiteral("Particle")});
  if (particle_role == vecto::core::Particle3DRole::system)
    available.push_back({AttributeTabId::particle_render, particle_render_scroll(), QStringLiteral("Render")});
  if (LayoutControls::available(editor_))
    available.push_back({AttributeTabId::layout, layout_attributes(), QStringLiteral("Layout")});
  // Selected Instances keep their master link and overrides here (INSTANCE-002).
  if (node_selected && std::ranges::all_of(editor_.session.selection().ordered, [&](const auto& id) {
        return editor_.session.document().find_instance(id) != nullptr; }))
    available.push_back({AttributeTabId::sources, instance_object_page(), QStringLiteral("Instance")});
  if (std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
        return vecto::core::modifier_input(editor_.session.document(), id) != nullptr; }))
    available.push_back({AttributeTabId::input, modifier_input_scroll(), QStringLiteral("Input")});
  if (std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
        return vecto::core::supports_geometry_output(editor_.session.displayed_document(), id); }))
    available.push_back({AttributeTabId::output, generate_output_attributes(), QStringLiteral("Output")});
  if(cloner_selected||point_selected) {
    if (selected_generate && selected_generate->kind == vecto::core::GenerateModifierKind::automata)
      available.push_back({AttributeTabId::simulation, automata_attributes(), QStringLiteral("Simulation")});
    if(cloner_selected)available.push_back({AttributeTabId::sources,cloner_attributes()->sources_page(),QStringLiteral("Sources")});
    available.push_back({AttributeTabId::child_transforms,
      cloner_selected?cloner_attributes()->child_transforms_page():point_generator_attributes()->child_transforms_page(),QStringLiteral("Child Transforms")});
    available.push_back({AttributeTabId::display,
      cloner_selected?cloner_attributes()->display_page():point_generator_attributes()->display_page(),QStringLiteral("Display")});
  }
  if (node_selected && editor_.session.document().find_field(*editor_.session.inspected_selection().primary))
    available.push_back({AttributeTabId::remap, field_remap_controls(),
                         QStringLiteral("Remap")});
  if (appearance_available)
    available.push_back({AttributeTabId::appearance, appearance_attributes_,
                         QStringLiteral("Appearance")});
  if (!editor_.images.audio_fx_owners().empty()) {
    available.push_back({AttributeTabId::audio_fx, audio_fx_controls_, QStringLiteral("Audio FX")});
    available.push_back({AttributeTabId::curve_probes, curve_probes_scroll_, QStringLiteral("Curve Probes")});
  }
  if (node_selected) {
    const auto& id = *editor_.session.inspected_selection().primary;
    const auto* generate = editor_.session.document().find_generate_modifier(id);
    if (editor_.session.document().point_source(id) || editor_.session.document().find_text(id) || editor_.session.document().find_blend(id) ||
        (generate &&
          (vecto::core::clones_child_sources(generate->kind) ||
          generate->kind == vecto::core::GenerateModifierKind::halftone ||
          generate->kind == vecto::core::GenerateModifierKind::speed_lines ||
          generate->kind == vecto::core::GenerateModifierKind::image_trace ||
          generate->kind == vecto::core::GenerateModifierKind::circle_packing ||
          generate->kind == vecto::core::GenerateModifierKind::puzzle ||
          generate->kind == vecto::core::GenerateModifierKind::repeat ||
          generate->kind ==
              vecto::core::GenerateModifierKind::connect_nearest)))
      available.push_back({AttributeTabId::effectors, effector_attributes_,
                           QStringLiteral("Effectors")});
    const auto* layout_group = editor_.session.document().find_group(id);
    const auto* primitive = editor_.session.document().find_primitive(id);
    const auto* time = editor_.session.displayed_document().find_field(id);
    const auto* splat_image = editor_.session.document().raster.find_image(id);
    const bool splat_owner = splat_image && (splat_image->splat || vecto::core::image_source_target(*splat_image));
    const bool field_owner = (time && (time->kind == vecto::core::FieldKind::time || vecto::core::field_accepts_parameter_inputs(time->kind))) || (layout_group && (layout_group->layout || (layout_group->particles_3d && ((layout_group->particles_3d->condition_property == vecto::core::Particle3DConditionProperty::field && layout_group->particles_3d->role == vecto::core::Particle3DRole::condition) ||
        (layout_group->particles_3d->kill_mode == vecto::core::Particle3DKillMode::field && layout_group->particles_3d->role == vecto::core::Particle3DRole::kill))))) || editor_.session.document().physics.find_physics_constraint(id) || editor_.session.document().physics.find_physics_force(id) || editor_.session.document().find_effector(id) ||
        editor_.session.document().find_bend(id) ||
        editor_.session.document().find_text(id) ||  // Text Content and typography (data-sources.md 9.6)
        splat_owner ||
        (primitive && primitive->kind != vecto::core::PrimitiveKind::qr_code &&
         primitive->kind != vecto::core::PrimitiveKind::barcode &&
         !vecto::core::artboard_frame_primitive(primitive->kind)) ||
        (generate && generate->kind != vecto::core::GenerateModifierKind::cloner &&
         generate->kind != vecto::core::GenerateModifierKind::maze &&
         generate->kind != vecto::core::GenerateModifierKind::maze_solution &&
         generate->kind != vecto::core::GenerateModifierKind::halftone &&
         generate->kind != vecto::core::GenerateModifierKind::image_trace &&
         generate->kind !=
              vecto::core::GenerateModifierKind::connect_nearest &&
         generate->kind != vecto::core::GenerateModifierKind::point_loom &&
         generate->kind != vecto::core::GenerateModifierKind::repeat &&
         generate->kind != vecto::core::GenerateModifierKind::repeat_step);
    if (field_owner)
      available.push_back({AttributeTabId::fields, field_attributes_,
                           QStringLiteral("Fields")});
  }

  if (!node_selected)
    available.push_back({AttributeTabId::color, artboard_controls_->color_page(), QStringLiteral("Color")});
#ifdef VECTO_HAS_PHYSICS
  if (!node_selected)
    available.push_back({AttributeTabId::physics, artboard_controls_->physics_page(), QStringLiteral("Physics")});
  const bool physics_available = std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    return vecto::core::object_capabilities(editor_.session.document(), id).physics_settings;
  });
  if (physics_available)
    available.push_back({AttributeTabId::physics, physics_attributes_scroll(), QStringLiteral("Physics")});
#endif

  // 3D settings and tags belong to selected owners. Selections made only of 3D
  // primitives, catchers and area lights show them on the Object tab instead.
  if (node_selected &&
      !real_3d_selection(editor_.session.document(), editor_.session.inspected_selection().ordered) &&
      std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
        return editor_.session.document().solids.solid(id) != nullptr ||
               editor_.session.document().planes.plane(id) != nullptr ||
               editor_.session.document().area_lights.area_light(id) != nullptr ||
                editor_.session.document().layers_3d.find(id) != nullptr;
      }))
    available.push_back({AttributeTabId::solid, solid_attributes_scroll(), QStringLiteral("3D")});
  // Export: File > Export 3D Layer settings of selected 3D Layers.
  if (node_selected && std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
        return editor_.session.document().layers_3d.find(id) != nullptr;
      }))
    available.push_back({AttributeTabId::layer_3d_export, layer_3d_export_scroll(), QStringLiteral("Export")});
  // Nodes: the primary object's graph stack (presets and user graphs).
  if (node_selected) if (const auto* object = editor_.session.document().object_of(*editor_.session.inspected_selection().primary); object && !object->node_graphs.empty())
    available.push_back({AttributeTabId::nodes, node_fx_attributes_scroll_, QStringLiteral("Nodes")});
  const bool appearance_target = context == "appearance-effect" || context == "appearance-style";
  if (appearance_target) {
    available = {{AttributeTabId::object, appearance_attributes_, QStringLiteral("Object")}};
    if (const auto effect = editor_.session.selected_effect()) {
      const auto* entries = editor_.session.document().effects.effect_entries(effect->definition, effect->effect);
      const auto found = entries ? std::ranges::find(*entries, effect->effect, &vecto::core::EffectEntry::id)
                                : std::vector<vecto::core::EffectEntry>::const_iterator{};
      // FX Groups and FX Graphs keep every setting on the Compositing tab.
      const bool fx_group = entries && found != entries->end() &&
          (found->type == vecto::core::EffectType::group || found->type == vecto::core::EffectType::fx_graph);
      available.clear();
      const auto type = entries && found != entries->end() ? found->type : vecto::core::EffectType::unknown;
      // A Set Appearance node has fills and strokes only: nothing to composite, mask or drive.
      const bool appearance_node = type == vecto::core::EffectType::set_appearance;
      if (!fx_group)
        available.push_back({AttributeTabId::object, appearance_attributes_,
                             appearance_node ? QStringLiteral("Appearance")
                             : type == vecto::core::EffectType::merge ? QStringLiteral("Merge")
                             : type == vecto::core::EffectType::fx_repeat ? QStringLiteral("Repeat")
                             : type == vecto::core::EffectType::fx_switch ? QStringLiteral("Switch")
                             : QStringLiteral("FX")});
      if (!appearance_node)
        available.push_back({AttributeTabId::compositing, appearance_attributes_->effect_compositing_page(),
                             QStringLiteral("Compositing")});
      // FX Graph nodes, FX nodes of object node graphs (and the FX Graph, for its Output) set up
      // their Mask input here.
      if (!appearance_node && entries && found != entries->end() && vecto::core::effect_has_mask_input(*found) &&
          (found->type == vecto::core::EffectType::fx_graph || vecto::core::fx_graph_container_of(*entries, *found) ||
           vecto::core::graph_effect_tag(editor_.session.document(), effect->definition, effect->effect)))
        available.push_back({AttributeTabId::mask, appearance_attributes_->effect_mask_page(), QStringLiteral("Mask")});
      if (!appearance_node && entries && found != entries->end() &&
          !vecto::core::effect_field_targets(*found).empty())
        available.push_back({AttributeTabId::fields, appearance_attributes_->effect_fields_page(),
                             QStringLiteral("Fields")});
    }
  }
  const bool audio_target = context == "audio-fx-tag" || context == "audio-fx-effect";
  if (audio_target)
    // One "Audio FX" tab for chain and effect selections, so switching between the clip,
    // a chain and an effect never lands on a differently named tab.
    available = context == "audio-fx-effect"
        ? std::vector<Tab>{{AttributeTabId::audio_fx, audio_fx_controls_, QStringLiteral("Audio FX")},
                           {AttributeTabId::fields, audio_fields_, QStringLiteral("Fields")}}
        : std::vector<Tab>{{AttributeTabId::audio_fx, audio_fx_controls_, QStringLiteral("Audio FX")}};
  if(materials_ && materials_->active()) {
    available={{AttributeTabId::basic,materials_->basic(),QStringLiteral("Basic")},
               {AttributeTabId::object,materials_->surface(),QStringLiteral("Surface")}};
  }
  const auto default_tab = appearance_target || audio_target ? available.front().id :
      asset_selected ? AttributeTabId::asset : own_layout ? AttributeTabId::layout :
      character_selected ? AttributeTabId::character : AttributeTabId::object;
  const auto available_id = [&](AttributeTabId id) {
    return std::ranges::any_of(available, [id](const Tab& tab) { return tab.id == id; });
  };
  AttributeTabId desired = current_attribute_tab();
  if (context_changed) {
    const auto remembered = attribute_tab_memory_.find(context);
    desired = remembered == attribute_tab_memory_.end()
        ? default_tab : remembered->second;
  }
  if (editor_.session.selected_effect() && editor_.session.selected_effect() != attribute_effect_) {
    desired = default_tab;
    shell_.workspace().active_panel = vecto::application::Panel::attributes;
    links_.activate_dock(QStringLiteral("attributes"));
  }
  attribute_effect_ = editor_.session.selected_effect();
  // Selected geometry or value nodes (MAT-010): their settings, under the node's title.
  if (const auto nodes = attribute_graph_nodes(editor_)) {
    graph_node_attributes()->refresh();
    available = {{AttributeTabId::object, object_attributes_, graph_node_attributes_->title()}};
    // A Primitive node's wired Fields (MAT-012b): its Fields list, as for an FX node.
    if (auto* fields = graph_node_attributes_->fieldsPage())
      available.push_back({AttributeTabId::fields, fields, QStringLiteral("Fields")});
    // An Image Texture's Mapping and Timing settings (shader-graph.md 5.5).
    if (auto* mapping = graph_node_attributes_->mappingPage())
      available.push_back({AttributeTabId::remap, mapping, QStringLiteral("Mapping")});
    if (auto* timing = graph_node_attributes_->timingPage())
      available.push_back({AttributeTabId::timing, timing, QStringLiteral("Timing")});
    if (!available_id(desired)) desired = AttributeTabId::object;
    if (nodes != attribute_graph_nodes_) {
      shell_.workspace().active_panel = vecto::application::Panel::attributes;
      links_.activate_dock(QStringLiteral("attributes"));
    }
  }
  attribute_graph_nodes_ = attribute_graph_nodes(editor_);

  if (editor_.point_tags.active_point_selection_tag()) {
    available = {{AttributeTabId::object, object_attributes_, QStringLiteral("Selection Tag")}};
    desired = AttributeTabId::object;
  }
  if (!editor_.constraints.selected_tags().empty()) {
    // The tag page plus its owner's Field list, where Strength Fields live.
    ensure_constraint_page();
    const auto tags = editor_.constraints.selected_tags();
    const auto is_material = [this](const auto& id) { return editor_.session.document().surface_materials.find_tag(id) != nullptr; };
    const bool any_material = std::ranges::any_of(tags, is_material);
    const bool all_material = std::ranges::all_of(tags, is_material);
    available = {{AttributeTabId::basic, constraint_tag_basic_scroll_, QStringLiteral("Basic")}};
    if (!any_material || all_material)
      available.push_back({AttributeTabId::object, object_attributes_, all_material ? QStringLiteral("Tag") : QStringLiteral("Constraint")});
    if(all_material)available.push_back({AttributeTabId::remap,constraint_tag_controls_->mapping_page(),QStringLiteral("Mapping")});
    if (!any_material) available.push_back({AttributeTabId::fields, field_attributes_, QStringLiteral("Fields")});
    if (any_material && !all_material) desired = AttributeTabId::basic;
    else if (desired != AttributeTabId::basic && !(all_material && desired==AttributeTabId::remap) && (any_material || desired != AttributeTabId::fields)) desired = AttributeTabId::object;
  }
  if (context == "motion-tracker") {
    // A tracker has no geometry output, appearance or physics. Its transform is fixed
    // (markers live in footage space): the shared Transform tab shows it read-only.
    available = {{AttributeTabId::basic, slice001_controls_, QStringLiteral("Basic")},
                 {AttributeTabId::transform, transform_attributes_, QStringLiteral("Transform")},
                 {AttributeTabId::object, object_attributes_, QStringLiteral("Tracker")}};
    if (desired != AttributeTabId::basic && desired != AttributeTabId::transform) desired = AttributeTabId::object;
  }
  if (context == "animation-track") {
    available = {{AttributeTabId::object, animation_track_attributes_, QStringLiteral("Animation Track")}};
    desired = AttributeTabId::object;
  }
  if (context == "animation-layer") {
    available = {{AttributeTabId::object, animation_layer_attributes_, QStringLiteral("Animation Layer")}};
    desired = AttributeTabId::object;
  }
  if (context == "animation-clip") {
    available = {{AttributeTabId::object, animation_clip_attributes_, QStringLiteral("Animation Clip")}};
    desired = AttributeTabId::object;
  }
  if (node_selected && !appearance_target && !audio_target && context != "animation-track" && context != "animation-layer" &&
      context != "animation-clip" &&
      context != "surface-material" && !editor_.point_tags.active_point_selection_tag() &&
      editor_.constraints.selected_tags().empty()) {
    if (asset_selected) available.push_back({AttributeTabId::asset, asset_scroll_, QStringLiteral("Asset")});
    available.push_back({AttributeTabId::custom, custom_scroll_, QStringLiteral("Custom")});
  }
  // Validate against the final context pages: Material tags add Mapping after
  // the owner's ordinary tabs, which need not include a remap page.
  // Selecting a character always opens its Character tab; the other tabs stay one click away.
  if (character_selected) {
    const auto& primary = *editor_.session.inspected_selection().primary;
    if (character_focus_ != primary) desired = AttributeTabId::character;
    character_focus_ = primary;
  } else {
    character_focus_.reset();
  }
  if (!available_id(desired)) desired = default_tab;
  const bool tabs_match = attributes_->count() == static_cast<int>(available.size()) &&
      std::ranges::all_of(available, [this, index = 0](const Tab& tab) mutable {
        const int i=index++;return attributes_->widget(i)==tab.page&&attributes_->tabBar()->tabData(i).toString()==tab.label;
      });
  configuring_attribute_tabs_ = true;
  const QSignalBlocker blocker(attributes_);
  if (!tabs_match) {
    while (attributes_->count() != 0) {
      auto* removed = attributes_->widget(0);
      attributes_->removeTab(0);
      removed->hide();
    }
    for (const auto& tab : available) {
      constrain_property_content(tab.page);
      const int index = attributes_->addTab(tab.page, tab.label);
      attributes_->tabBar()->setTabData(index, tab.label);
    }
    refresh_attribute_tab_icons();
  }
  const auto target = std::ranges::find_if(
      available, [desired](const Tab& tab) { return tab.id == desired; });
  if (target != available.end()) attributes_->setCurrentWidget(target->page);
  configuring_attribute_tabs_ = false;
  attribute_context_key_ = context;
  if (context_changed) restore_attribute_folds(context);

  if (context == "animation-track") {
    links_.set_dock_tool_tip(QStringLiteral("Attributes · %1 animation tracks")
        .arg(editor_.timeline.timeline_selection().tracks.size()));
  } else if (const auto* tag = editor_.point_tags.active_point_selection_tag()) {
    links_.set_dock_tool_tip(QStringLiteral("Attributes · %1%2")
        .arg(QString::fromStdString(tag->name), editor_.point_tags.point_tag_editing()
            ? QStringLiteral(" · EDITING") : QString{}));
  } else if (context=="surface-material") {
    links_.set_dock_tool_tip(QStringLiteral("Attributes · Materials"));
  } else if (!node_selected) {
    links_.set_dock_tool_tip(QStringLiteral("Attributes · Artboard"));
  } else if (editor_.session.inspected_selection().ordered.size() > 1) {
    links_.set_dock_tool_tip(QStringLiteral("Attributes · %1 selected")
                                    .arg(editor_.session.inspected_selection().ordered.size()));
  } else {
    links_.set_dock_tool_tip(QStringLiteral("Attributes · %1")
        .arg(QString::fromStdString(std::string(
            editor_.session.document().name_of(*editor_.session.inspected_selection().primary)))));
  }
}

}  // namespace vecto_desktop
