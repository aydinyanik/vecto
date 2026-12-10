#pragma once
// The Attributes panel: the attribute tabs, the Object tab's page per node type,
// every attribute page's controls, the tab and fold memory per inspected context,
// and their sync. The window links it to the timeline, the Object Manager and
// the docks.
#include <array>
#include <memory>
#include "desktop_shell.hpp"

#include "vecto/core/editor_types.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/reference_organization.hpp"

#include <QtCore/QSet>
#include <QtWidgets/QWidget>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class QJsonObject;
class QScrollArea;
class QStackedWidget;
class QTabWidget;

namespace vecto::ui::windows {
class AudioFxControls;
class MaterialControls;
enum class AttributeTabId : std::uint8_t;
class AlembicControls;
class AnimationTrackControls;
class AnimationLayerControls;
class AnimationClipControls;
class ArtboardManagerControls;
class AssignmentControls;
class ClonerControls;
class CurveProbeControls;
class CompositionControls;
class CustomPropertyControls;
class EffectorFieldPropertyControls;
class GenerateControls;
class ModifierInputControls;
class ParticleSectionControls;
class ImageControls;
class MotionTrackerControls;
class InstanceControls;
class LayoutControls;
class NodeFxStackControls;
class NodeGraphNodeAttributes;
class ObjectPropertiesControls;
class PaintLayerControls;
class PhysicsControls;
class PhysicsForceControls;
class HingeControls;
class PointCloudControls;
class PointGeneratorControls;
class PointSelectionTagControls;
class ConstraintTagControls;
class Slice001Controls;
class SolidControls;
class MaskObjectControls;
class NullObjectControls;
class CharacterPage;
class ScanCleanupControls;
class Layer3DControls;
class Layer3DExportControls;
class Slice002Controls;
class Slice003Controls;
class Slice004Controls;
class Slice005Controls;
class TransformAttributesControls;
}

namespace vecto_desktop {

class DesktopHarnessWindow;

class AttributesPanel final : public QWidget {
 public:
  struct Links final {
    std::function<void()> refresh_transport;
    std::function<void()> add_rig_chain;
    std::function<std::optional<vecto::core::Uuid>()> focused_style;
    std::function<void(const QString& panel)> activate_dock;
    std::function<void(const QString& tip)> set_dock_tool_tip;
    std::function<void()> reset_coordinates;
  };
  // Values of one window sync that the attribute pages read.
  struct PageSync final {
    std::function<void(const char*)> section;
    QJsonObject* section_timings{};
    bool retain_tangent_ui{};
    bool transform_tangent_preview{};
    bool text_selected{};
    bool generate_selected{};
    bool cloner_selected{};
    bool point_cloud_selected{};
  };

  AttributesPanel(DesktopShell& shell, QWidget* parent, Links links);

  // Built in startup order: the artboard controls, the pages, then (after the
  // window's Appearance popover) the tabs.
  void create_artboard_controls();
  // Reports local construction milestones synchronously; never retains the callback.
  void create_pages(const std::function<void(const QString&)>& progress = {});
  void finish_tabs();

  // One window sync, in the order the window refreshes its panels.
  void begin_sync(bool retain_value_ui);
  void sync_sources();
  // Reports the Physics page time to `section` before syncing the Nodes page.
  void sync_physics_and_nodes(const std::function<void(const char*)>& section);
  void sync_artboard();
  void sync_point_tags();
  void configure_and_expose();
  QWidget* materials_panel() const;
  void sync_animation_tracks();
  void sync_pages(const PageSync& sync);
  void sync_primitive_draw(bool node_tool_active);

  [[nodiscard]] std::string attribute_context_key() const;
  [[nodiscard]] vecto::ui::windows::AttributeTabId current_attribute_tab() const noexcept;
  void remember_attribute_tab();
  void remember_attribute_folds();
  void restore_attribute_folds(const std::string& context);
  void configure_attribute_tabs();
  void select_object_attribute_editor();
  void open_custom_controls();
  void edit_asset_interface();

  [[nodiscard]] QTabWidget* tabs() const noexcept { return attributes_; }
  [[nodiscard]] QStackedWidget* object_attributes() const noexcept { return object_attributes_; }
#define VECTO_ATTRIBUTE_ACCESSOR(type, name) \
  [[nodiscard]] type* name() const noexcept { return name##_; }
// Pages built on first use: the accessor builds them (see ensure_text_page()).
#define VECTO_LAZY_ATTRIBUTE_ACCESSOR(type, name, ensure) \
  [[nodiscard]] type* name() { ensure(); return name##_; }
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::PointSelectionTagControls, point_tag_controls, ensure_point_tag_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, point_tag_scroll, ensure_point_tag_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::ConstraintTagControls, constraint_tag_controls, ensure_constraint_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, constraint_tag_scroll, ensure_constraint_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::NodeGraphNodeAttributes, graph_node_attributes, ensure_graph_node_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, graph_node_scroll, ensure_graph_node_page)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::AlembicControls, alembic_controls)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::ImageControls, image_controls)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::PaintLayerControls, paint_layer_controls)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, paint_layer_object_page, ensure_paint_layer_page)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::ArtboardManagerControls, artboard_controls)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, text_attributes_scroll, ensure_text_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, bend_attributes_scroll, ensure_bend_page)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::Slice001Controls, slice001_controls)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::TransformAttributesControls, transform_attributes)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::AnimationTrackControls, animation_track_attributes)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::ObjectPropertiesControls, object_properties)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::Slice002Controls, slice002_controls, ensure_text_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::Slice003Controls, bend_attributes, ensure_bend_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::Slice004Controls, boolean_attributes, ensure_boolean_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::GenerateControls, generate_attributes, ensure_generate_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::GenerateControls, generate_output_attributes, ensure_generate_output_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, modifier_input_scroll, ensure_modifier_input_page)
  // 3D particle Particle (Emitters, Groups) and Render (System) tabs.
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, particle_appearance_scroll, ensure_particle_pages)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, particle_render_scroll, ensure_particle_pages)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::ClonerControls, cloner_attributes, ensure_cloner_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::GenerateControls, automata_attributes, ensure_automata_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::InstanceControls, instance_attributes, ensure_instance_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::CompositionControls, composition_attributes, ensure_composition_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, composition_object_page, ensure_composition_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::PhysicsControls, physics_attributes, ensure_physics_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, physics_attributes_scroll, ensure_physics_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, simulation_object_page, ensure_simulation_object_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, solid_attributes_scroll, ensure_solid_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, layer_3d_export_scroll, ensure_layer_3d_export_page)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::NodeFxStackControls, node_fx_attributes)
  VECTO_ATTRIBUTE_ACCESSOR(QScrollArea, node_fx_attributes_scroll)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::PointGeneratorControls, point_generator_attributes, ensure_point_generator_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::LayoutControls, layout_attributes, ensure_layout_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, point_generator_scroll, ensure_point_generator_page)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::PointCloudControls, point_cloud_attributes)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QScrollArea, point_cloud_attributes_scroll, ensure_point_cloud_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::EffectorFieldPropertyControls, effector_object_controls, ensure_effector_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::EffectorFieldPropertyControls, field_object_controls, ensure_field_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(vecto::ui::windows::EffectorFieldPropertyControls, field_remap_controls, ensure_field_page)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::AssignmentControls, effector_attributes)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::AssignmentControls, field_attributes)
  VECTO_ATTRIBUTE_ACCESSOR(vecto::ui::windows::Slice005Controls, appearance_attributes)
  VECTO_ATTRIBUTE_ACCESSOR(QWidget, artboard_object_page)
  VECTO_ATTRIBUTE_ACCESSOR(QWidget, generic_object_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, text_object_page, ensure_text_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, bend_object_page, ensure_bend_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, boolean_object_page, ensure_boolean_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, generate_object_page, ensure_generate_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, cloner_object_page, ensure_cloner_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, instance_object_page, ensure_instance_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, point_cloud_object_page, ensure_point_cloud_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, effector_object_page, ensure_effector_page)
  VECTO_LAZY_ATTRIBUTE_ACCESSOR(QWidget, field_object_page, ensure_field_page)
#undef VECTO_ATTRIBUTE_ACCESSOR
#undef VECTO_LAZY_ATTRIBUTE_ACCESSOR
  // Applied to the Text page whenever it is built.
  void set_relink_font_files(std::function<void(std::vector<vecto::core::ReferenceUse>, QString)> relink);
  // Applied to the Constraint tag page whenever it is built.
  void set_save_pose_to_library(std::function<void(const vecto::core::Uuid& tag, const vecto::core::Uuid& pose)> save);

 private:
  // The Windows attribute-tab smoke checks the tab memory directly.
  friend class DesktopHarnessWindow;
  bool refresh_panel(const QWidget* panel);
  void setup_attribute_tab_chrome();
  void refresh_attribute_tab_icons();
  [[nodiscard]] QStackedWidget* tab_pages() const;
  void ensure_text_page();
  void ensure_physics_page();
  void ensure_simulation_object_page();
  void ensure_solid_page();
  void ensure_layer_3d_export_page();
  void ensure_bend_page();
  void ensure_boolean_page();
  void ensure_generate_page();
  void ensure_generate_output_page();
  void ensure_modifier_input_page();
  void ensure_particle_pages();
  void ensure_tracking_page();
  void ensure_cloner_page();
  void ensure_automata_page();
  void ensure_instance_page();
  void ensure_composition_page();
  void ensure_layout_page();
  void ensure_point_generator_page();
  void ensure_point_cloud_page();
  void ensure_paint_layer_page();
  void ensure_effector_page();
  void ensure_field_page();
  void ensure_mask_page();
  void ensure_null_page();
  void ensure_character_page();
  // The Object page of selections made only of 3D primitives, catchers and area lights.
  void ensure_solid_object_page();
  void ensure_scan_page();
  void ensure_point_tag_page();
  void ensure_constraint_page();
  void ensure_graph_node_page();
  // Selects an object page, building it on first use.
  [[nodiscard]] QWidget* tracking_page() { ensure_tracking_page(); return tracking_page_; }
  [[nodiscard]] QWidget* mask_object_page() { ensure_mask_page(); return mask_object_page_; }
  [[nodiscard]] QWidget* null_object_page() { ensure_null_page(); return null_object_page_; }
  [[nodiscard]] QWidget* character_scroll() { ensure_character_page(); return character_scroll_; }
  [[nodiscard]] QWidget* solid_object_page() { ensure_solid_object_page(); return solid_object_page_; }
  [[nodiscard]] QWidget* scan_object_page() { ensure_scan_page(); return scan_object_page_; }
  [[nodiscard]] vecto::ui::windows::ProductCanvas& canvas() const { return shell_.canvas(); }
  void sync_panels() { shell_.sync_panels({}); }
  // Reference fields: select the double-clicked object in the Object Manager and inspector.
  void select_referenced_object(const vecto::core::Uuid& id);
  void sync_panel_values() { shell_.sync_panels({.value_preview = true}); }
  void show_status(const QString& message) { shell_.show_status(message); }

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  Links links_;
  bool retain_value_ui_{};
  vecto::ui::windows::PointSelectionTagControls* point_tag_controls_{};
  QScrollArea* point_tag_scroll_{};
  vecto::ui::windows::ConstraintTagControls* constraint_tag_controls_{};
  QScrollArea* constraint_tag_scroll_{};
  QScrollArea* constraint_tag_basic_scroll_{};
  vecto::ui::windows::NodeGraphNodeAttributes* graph_node_attributes_{};
  QScrollArea* graph_node_scroll_{};
  vecto::ui::windows::AlembicControls* alembic_controls_{};
  vecto::ui::windows::MotionTrackerControls* tracking_controls_{};
  QScrollArea* tracking_page_{}; // scroll boundary of the Tracker page
  vecto::ui::windows::ImageControls* image_controls_{};
  vecto::ui::windows::Slice005Controls* audio_fx_controls_{};
  // An audio effect's Fields tab, and the clip's Curve Probes tab.
  vecto::ui::windows::AssignmentControls* audio_fields_{};
  vecto::ui::windows::CurveProbeControls* curve_probes_{};
  QScrollArea* curve_probes_scroll_{};
  vecto::ui::windows::PaintLayerControls* paint_layer_controls_{};
  QWidget* paint_layer_object_page_{};
  // Attribute panels skipped by a structural refresh while their page was hidden.
  QSet<const QWidget*> attribute_panels_dirty_;
  vecto::ui::windows::ArtboardManagerControls* artboard_controls_{};
  std::shared_ptr<vecto::ui::windows::MaterialControls> materials_;
  QTabWidget* attributes_{};
  QStackedWidget* object_attributes_{};
  QScrollArea *text_attributes_scroll_{}, *bend_attributes_scroll_{};
  vecto::ui::windows::Slice001Controls* slice001_controls_{};
  vecto::ui::windows::CustomPropertyControls *custom_controls_{}, *asset_controls_{};
  QScrollArea *custom_scroll_{}, *asset_scroll_{};
  vecto::ui::windows::TransformAttributesControls* transform_attributes_{};
  vecto::ui::windows::AnimationTrackControls* animation_track_attributes_{};
  vecto::ui::windows::AnimationLayerControls* animation_layer_attributes_{};
  vecto::ui::windows::AnimationClipControls* animation_clip_attributes_{};
  vecto::ui::windows::ObjectPropertiesControls* object_properties_{};
  vecto::ui::windows::Slice002Controls* slice002_controls_{};
  std::function<void(std::vector<vecto::core::ReferenceUse>, QString)> relink_font_files_;
  std::function<void(const vecto::core::Uuid&, const vecto::core::Uuid&)> save_pose_to_library_;
  vecto::ui::windows::Slice003Controls* bend_attributes_{};
  vecto::ui::windows::Slice004Controls* boolean_attributes_{};
  vecto::ui::windows::GenerateControls* generate_attributes_{};
  vecto::ui::windows::GenerateControls* automata_attributes_{};
  vecto::ui::windows::GenerateControls* generate_output_attributes_{};
  vecto::ui::windows::ModifierInputControls* modifier_input_attributes_{};
  QScrollArea* modifier_input_scroll_{};
  std::array<vecto::ui::windows::ParticleSectionControls*,2> particle_pages_{};
  QScrollArea* particle_appearance_scroll_{};
  QScrollArea* particle_render_scroll_{};
  vecto::ui::windows::ClonerControls* cloner_attributes_{};
  vecto::ui::windows::InstanceControls* instance_attributes_{};
  vecto::ui::windows::CompositionControls* composition_attributes_{};
  QWidget* composition_object_page_{};
  vecto::ui::windows::PhysicsControls* physics_attributes_{};
  QScrollArea* physics_attributes_scroll_{};
  QScrollArea* simulation_object_page_{};
  vecto::ui::windows::PhysicsForceControls* force_attributes_{};
  vecto::ui::windows::HingeControls* physics_constraint_attributes_{};
  vecto::ui::windows::SolidControls* solid_attributes_{};
  vecto::ui::windows::SolidControls* solid_object_attributes_{};
  QScrollArea* solid_object_page_{};
  vecto::ui::windows::Layer3DControls* layer_3d_attributes_{};
  vecto::ui::windows::Layer3DExportControls* layer_3d_export_attributes_{};
  QScrollArea* layer_3d_export_scroll_{};
  QScrollArea* solid_attributes_scroll_{};
  vecto::ui::windows::NodeFxStackControls* node_fx_attributes_{};
  QScrollArea* node_fx_attributes_scroll_{};
  vecto::ui::windows::PointGeneratorControls* point_generator_attributes_{};
  vecto::ui::windows::LayoutControls* layout_attributes_{};
  QScrollArea* point_generator_scroll_{};
  vecto::ui::windows::PointCloudControls* point_cloud_attributes_{};
  QScrollArea* point_cloud_attributes_scroll_{};
  vecto::ui::windows::EffectorFieldPropertyControls *effector_object_controls_{}, *field_object_controls_{},
      *field_remap_controls_{};
  vecto::ui::windows::AssignmentControls *effector_attributes_{}, *field_attributes_{};
  vecto::ui::windows::Slice005Controls* appearance_attributes_{};
  QWidget *artboard_object_page_{}, *generic_object_page_{}, *text_object_page_{},
      *bend_object_page_{}, *boolean_object_page_{}, *generate_object_page_{},
      *cloner_object_page_{}, *instance_object_page_{}, *point_cloud_object_page_{},
      *effector_object_page_{}, *field_object_page_{}, *mask_object_page_{}, *null_object_page_{}, *scan_object_page_{};
  vecto::ui::windows::MaskObjectControls* mask_object_controls_{};
  vecto::ui::windows::NullObjectControls* null_object_controls_{};
  // The Character tab of a Null inside a defined character.
  QScrollArea* character_scroll_{};
  vecto::ui::windows::CharacterPage* character_page_{};
  vecto::ui::windows::ScanCleanupControls* scan_controls_{};
  std::unordered_map<std::string, vecto::ui::windows::AttributeTabId> attribute_tab_memory_;
  std::unordered_map<std::string, std::unordered_map<std::string, bool>>
      attribute_fold_memory_;
  std::string attribute_context_key_;
  std::optional<vecto::core::EffectSelection> attribute_effect_;
  // The character Null the Character tab last took focus for; selecting another one focuses it again.
  std::optional<vecto::core::Uuid> character_focus_;
  std::optional<vecto::core::GraphNodeSelection> attribute_graph_nodes_;
  bool configuring_attribute_tabs_{};
};

}  // namespace vecto_desktop
