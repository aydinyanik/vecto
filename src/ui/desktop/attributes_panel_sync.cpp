#include "vecto/core/motion_tracking.hpp"
#include "attributes_panel.hpp"
#include "../windows/material_controls.hpp"
#include "../windows/particle_section_controls.hpp"
#include "../windows/curve_probe_controls.hpp"
#include "../windows/audio_fx_controls.hpp"
#include "../windows/custom_property_controls.hpp"
#include "../windows/node_graph_node_attributes.hpp"

#include "attributes_panel_includes.hpp"

namespace vecto_desktop {

using namespace vecto::ui::windows;

void AttributesPanel::begin_sync(bool retain_value_ui) { retain_value_ui_ = retain_value_ui; if(materials_)materials_->refresh(); }

// Inactive tabs are sampled on activation. Use the active page, rather than
// child visibility, so collapsed sections still receive current values.
// Structural refreshes also skip panels on hidden attribute pages; they stay
// dirty until a later refresh finds them on the active page (tab activation
// refreshes, and tab configuration re-checks earlier skipped panels).
bool AttributesPanel::refresh_panel(const QWidget* panel) {
  const QWidget* page = attributes_->currentWidget();
  if (page == object_attributes_) page = object_attributes_->currentWidget();
  const bool cloner_page = panel == cloner_attributes_ && cloner_attributes_ &&
      (page == cloner_attributes_->sources_page() || page == cloner_attributes_->child_transforms_page() ||
       page == cloner_attributes_->display_page());
  const bool active = page && (page == panel || page->isAncestorOf(panel) || cloner_page);
  if (retain_value_ui_) {
    if (active) attribute_panels_dirty_.remove(panel);
    return active;
  }
  if (active || !attributes_->isAncestorOf(panel)) {
    attribute_panels_dirty_.remove(panel);
    return true;
  }
  attribute_panels_dirty_.insert(panel);
  return false;
}

void AttributesPanel::sync_sources() {
  if (tracking_controls_ && refresh_panel(tracking_controls_)) tracking_controls_->refresh();
#ifdef VECTO_ALEMBIC
  if (alembic_controls_ && refresh_panel(alembic_controls_)) alembic_controls_->refresh();
#endif
#ifdef VECTO_LINKED_IMAGES
  if (image_controls_) {
    image_controls_->sync_sources();
    if (refresh_panel(image_controls_)) image_controls_->refresh();
  }
  if (audio_fx_controls_ && refresh_panel(audio_fx_controls_)) audio_fx_controls_->refresh();
  if (audio_fields_ && refresh_panel(audio_fields_)) audio_fields_->refresh();
  if (curve_probes_scroll_ && refresh_panel(curve_probes_scroll_)) curve_probes_->refresh();
#endif
}

void AttributesPanel::sync_physics_and_nodes(const std::function<void(const char*)>& section) {
  if (force_attributes_ && refresh_panel(force_attributes_)) force_attributes_->refresh();
  if (physics_constraint_attributes_ && refresh_panel(physics_constraint_attributes_)) physics_constraint_attributes_->refresh();
  if (physics_attributes_ && refresh_panel(physics_attributes_)) physics_attributes_->refresh();
  if (solid_attributes_ && refresh_panel(solid_attributes_)) solid_attributes_->refresh();
  if (solid_object_attributes_ && refresh_panel(solid_object_attributes_)) solid_object_attributes_->refresh();
  if (layer_3d_attributes_ && refresh_panel(layer_3d_attributes_)) layer_3d_attributes_->refresh();
  if (layer_3d_export_attributes_ && refresh_panel(layer_3d_export_scroll_)) layer_3d_export_attributes_->refresh();
  section("physics");
  if (node_fx_attributes_ && refresh_panel(node_fx_attributes_)) {
    std::vector<vecto::core::AnimationPropertyAddress> owners;
    if (editor_.session.inspected_selection().primary) owners.push_back({*editor_.session.inspected_selection().primary, {}});
    node_fx_attributes_->setTargets(std::move(owners));
    node_fx_attributes_->refresh();
  }
}

void AttributesPanel::sync_artboard() {
  if (refresh_panel(artboard_controls_) || refresh_panel(artboard_controls_->physics_page()) ||
      refresh_panel(artboard_controls_->color_page()))
    artboard_controls_->refresh();
}

void AttributesPanel::sync_point_tags() {
  if (point_tag_controls_ && refresh_panel(point_tag_controls_)) point_tag_controls_->refresh();
  // A Primitive node's Fields list is a peer tab of its page (MAT-012b).
  if (graph_node_attributes_ && (refresh_panel(graph_node_attributes_) || refresh_panel(graph_node_attributes_->fieldsList()) ||
      (graph_node_attributes_->mappingPage() && refresh_panel(graph_node_attributes_->mappingPage())) ||
      (graph_node_attributes_->timingPage() && refresh_panel(graph_node_attributes_->timingPage()))))
    graph_node_attributes_->refresh();
  if (constraint_tag_controls_ && (refresh_panel(constraint_tag_controls_) ||
      refresh_panel(constraint_tag_controls_->basic_page()) || refresh_panel(constraint_tag_controls_->mapping_page()))) constraint_tag_controls_->refresh();
}

void AttributesPanel::configure_and_expose() {
  configure_attribute_tabs();
  // Tab selection can expose panels skipped earlier in this refresh.
  const auto exposed = [&](const QWidget* panel) {
    return panel && attribute_panels_dirty_.contains(panel) && refresh_panel(panel);
  };
  if (exposed(tracking_controls_)) tracking_controls_->refresh();
  if (exposed(automata_attributes_)) automata_attributes_->refresh();
  for (auto* page : particle_pages_) if (exposed(page)) page->refresh();
#ifdef VECTO_LINKED_IMAGES
  if (exposed(image_controls_)) image_controls_->refresh();
  if (exposed(audio_fx_controls_)) audio_fx_controls_->refresh();
  if (exposed(audio_fields_)) audio_fields_->refresh();
  if (exposed(curve_probes_scroll_)) curve_probes_->refresh();
#endif
#ifdef VECTO_ALEMBIC
  if (exposed(alembic_controls_)) alembic_controls_->refresh();
#endif
  if (exposed(physics_attributes_)) physics_attributes_->refresh();
  if (exposed(force_attributes_)) force_attributes_->refresh();
  if (exposed(physics_constraint_attributes_)) physics_constraint_attributes_->refresh();
  if (exposed(solid_attributes_)) solid_attributes_->refresh();
  if (exposed(solid_object_attributes_)) solid_object_attributes_->refresh();
  if (exposed(layer_3d_attributes_)) layer_3d_attributes_->refresh();
  if (exposed(layer_3d_export_scroll_)) layer_3d_export_attributes_->refresh();
  if (exposed(node_fx_attributes_)) {
    std::vector<vecto::core::AnimationPropertyAddress> owners;
    if (editor_.session.inspected_selection().primary) owners.push_back({*editor_.session.inspected_selection().primary, {}});
    node_fx_attributes_->setTargets(std::move(owners));
    node_fx_attributes_->refresh();
  }
  if (exposed(artboard_controls_) || exposed(artboard_controls_->physics_page()) ||
      exposed(artboard_controls_->color_page()))
    artboard_controls_->refresh();
  if (exposed(point_tag_controls_)) point_tag_controls_->refresh();
  if (graph_node_attributes_ && (exposed(graph_node_attributes_) || exposed(graph_node_attributes_->fieldsList()) ||
      (graph_node_attributes_->mappingPage() && exposed(graph_node_attributes_->mappingPage())) ||
      (graph_node_attributes_->timingPage() && exposed(graph_node_attributes_->timingPage()))))
    graph_node_attributes_->refresh();
  if (constraint_tag_controls_ && (exposed(constraint_tag_controls_) ||
      exposed(constraint_tag_controls_->basic_page()) || exposed(constraint_tag_controls_->mapping_page()))) constraint_tag_controls_->refresh();
}

void AttributesPanel::sync_animation_tracks() {
  if (refresh_panel(animation_track_attributes_))
    animation_track_attributes_->refresh();
  if (refresh_panel(animation_layer_attributes_)) animation_layer_attributes_->refresh();
  if (refresh_panel(animation_clip_attributes_)) animation_clip_attributes_->refresh();
}

// The only pages a primitive being drawn can change: its size and its position.
void AttributesPanel::sync_primitive_draw(bool node_tool_active) {
  retain_value_ui_ = true;
  if (refresh_panel(transform_attributes_)) transform_attributes_->refresh(false);
  if (refresh_panel(object_properties_)) object_properties_->refresh(nullptr, false, node_tool_active);
}

void AttributesPanel::sync_pages(const PageSync& sync) {
  if (!sync.retain_tangent_ui && refresh_panel(slice001_controls_)) slice001_controls_->refresh();
  sync.section("basic_attributes");
  if (refresh_panel(custom_controls_)) custom_controls_->refresh();
  if (refresh_panel(asset_controls_)) asset_controls_->refresh();
  if (refresh_panel(transform_attributes_)) transform_attributes_->refresh(sync.transform_tangent_preview);
  sync.section("transform_attributes");
  if (sync.text_selected && slice002_controls_ && refresh_panel(slice002_controls_)) slice002_controls_->refresh();
  if (bend_attributes_ && refresh_panel(bend_attributes_) && editor_.session.inspected_selection().primary &&
      editor_.session.document().find_bend(*editor_.session.inspected_selection().primary))
    bend_attributes_->refresh();
  if (boolean_attributes_ && refresh_panel(boolean_attributes_) && editor_.session.inspected_selection().primary &&
      editor_.session.document().find_boolean(*editor_.session.inspected_selection().primary))
    boolean_attributes_->refresh();
  if (instance_attributes_ && refresh_panel(instance_attributes_) && editor_.session.selection().primary &&
      editor_.session.document().find_instance(*editor_.session.selection().primary))
    instance_attributes_->refresh();
  if (composition_attributes_ && refresh_panel(composition_attributes_) && editor_.session.inspected_selection().primary)
    if (const auto* group = editor_.session.document().find_group(*editor_.session.inspected_selection().primary); group && group->composition) composition_attributes_->refresh();
  if (sync.generate_selected && generate_attributes_ && refresh_panel(generate_attributes_)) {
    generate_attributes_->refresh();
  }
  if (modifier_input_attributes_ && refresh_panel(modifier_input_attributes_)) modifier_input_attributes_->refresh();
  for (auto* page : particle_pages_) if (page && refresh_panel(page)) page->refresh();
  if (generate_output_attributes_ && refresh_panel(generate_output_attributes_) && std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
        return vecto::core::supports_geometry_output(editor_.session.displayed_document(), id); }))
    generate_output_attributes_->refresh();
  if (sync.cloner_selected && cloner_attributes_ && refresh_panel(cloner_attributes_)) cloner_attributes_->refresh();
  if (sync.cloner_selected && automata_attributes_ && refresh_panel(automata_attributes_)) automata_attributes_->refresh();
  if (point_generator_attributes_ && refresh_panel(point_generator_attributes_) && editor_.session.inspected_selection().primary &&
      editor_.session.document().find_point_generator(*editor_.session.inspected_selection().primary))
    point_generator_attributes_->refresh(canvas().node_tool_active());
  if (layout_attributes_ && refresh_panel(layout_attributes_) && LayoutControls::available(editor_)) layout_attributes_->refresh();
  if (sync.point_cloud_selected && point_cloud_attributes_ && refresh_panel(point_cloud_attributes_)) point_cloud_attributes_->refresh();
  if (effector_object_controls_ && refresh_panel(effector_object_controls_) && editor_.session.inspected_selection().primary && editor_.session.document().find_effector(*editor_.session.inspected_selection().primary))
    effector_object_controls_->refresh();
  if (editor_.session.inspected_selection().primary && editor_.session.document().find_field(*editor_.session.inspected_selection().primary)) {
    if (field_object_controls_ && refresh_panel(field_object_controls_)) field_object_controls_->refresh();
    if (field_remap_controls_ && refresh_panel(field_remap_controls_)) field_remap_controls_->refresh();
  }
  if (editor_.session.inspected_selection().primary && editor_.session.document().masks.find(*editor_.session.inspected_selection().primary) &&
      mask_object_controls_ && refresh_panel(mask_object_controls_)) mask_object_controls_->refresh();
  if (editor_.session.inspected_selection().primary &&
      vecto::core::null_display_of(editor_.session.document(), *editor_.session.inspected_selection().primary) &&
      null_object_controls_ && refresh_panel(null_object_controls_)) null_object_controls_->refresh();
  // The Character tab; a Null outside any character still refreshes it, which ends chain editing.
  if (editor_.session.inspected_selection().primary &&
      vecto::core::null_display_of(editor_.session.document(), *editor_.session.inspected_selection().primary) &&
      character_page_ && (refresh_panel(character_scroll_) || !CharacterPage::available(editor_)))
    character_page_->refresh();
  if (editor_.session.inspected_selection().primary &&
      vecto::core::scanned_drawing_layer(editor_.session.document(), *editor_.session.inspected_selection().primary) &&
      scan_controls_ && refresh_panel(scan_controls_)) scan_controls_->refresh();
  if (refresh_panel(effector_attributes_)) effector_attributes_->refresh();
  if (refresh_panel(field_attributes_)) field_attributes_->refresh();
  sync.section("specialized_attributes");
  // An FX's Compositing, Mask and Fields pages are peer tabs hosted by the Appearance FX
  // controls; edits, undo and playback reach them only through that host's refresh.
  if (refresh_panel(appearance_attributes_) || refresh_panel(appearance_attributes_->effect_compositing_page()) ||
      refresh_panel(appearance_attributes_->effect_mask_page()) ||
      refresh_panel(appearance_attributes_->effect_fields_page()))
    appearance_attributes_->refresh();
  sync.section("appearance_attributes");
  if (refresh_panel(object_properties_))
    object_properties_->refresh(sync.section_timings, sync.retain_tangent_ui, canvas().node_tool_active());
}

}  // namespace vecto_desktop
