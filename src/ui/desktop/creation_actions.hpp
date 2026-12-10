#pragma once
// The creation actions: every action that creates an object (shapes, primitives,
// rig, generators, modifiers, deformers, effectors and fields) in the insertion
// mode its modifier keys select, and the Objects, Modifiers, Generators and FX menus
// that list them. The Create toolbar and the Create menu share these actions.
#include "desktop_shell.hpp"
#include "../windows/effector_field_creation_catalog.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/modifier_menu_catalog.hpp"

#include <QtCore/QObject>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

class QAction;
class QMenu;
class QWidget;
namespace vecto::core { enum class CreationMode : std::uint8_t; struct EffectSelection; }

namespace vecto_desktop {

// The insertion mode the held modifier keys select (Shift child, Alt parent, Ctrl sibling).
[[nodiscard]] vecto::core::CreationMode current_creation_mode();

// QAction property holding the action's vecto::core::kModifierMenuEntries id.
inline constexpr char kModifierMenuEntryProperty[] = "modifierMenuEntry";

class CreationActions final : public QObject {
 public:
  struct Hooks final {
    std::function<void(vecto::core::CreationMode)> import_alembic;
    std::function<std::optional<vecto::core::Uuid>()> effect_target;
    std::function<void()> inspect_added_effect;
    std::function<std::vector<vecto::core::EffectSelection>()> effect_selection;
  };

  CreationActions(DesktopShell& shell, QWidget& window, Hooks hooks);

  void populate_objects_menu(QMenu& menu);
  void populate_modifiers_menu(QMenu& menu);
  void populate_generators_menu(QMenu& menu);
  void populate_fields_menu(QMenu& menu);
  void populate_fx_menu(QMenu& menu, const QString& action_prefix, const QString& menu_prefix);
  void sync_selection();

  [[nodiscard]] QAction* create_artboard_action() const noexcept { return create_artboard_action_; }
  [[nodiscard]] QAction* create_material_action() const noexcept { return create_material_action_; }
  [[nodiscard]] QAction* create_rectangle_action() const noexcept { return create_rectangle_action_; }
  [[nodiscard]] QAction* create_background_action() const noexcept { return create_background_action_; }
  [[nodiscard]] QAction* create_group_action() const noexcept { return create_group_action_; }
  [[nodiscard]] QAction* create_filter_layer_action() const noexcept { return create_filter_layer_action_; }
  [[nodiscard]] QAction* create_instance_action() const noexcept { return create_instance_action_; }
  [[nodiscard]] QAction* create_packing_action() const noexcept { return create_packing_action_; }
  [[nodiscard]] QAction* create_blend_action() const noexcept { return create_blend_action_; }
  [[nodiscard]] QAction* create_dimension_action() const noexcept { return create_dimension_action_; }
  [[nodiscard]] QAction* add_rig_chain_action() const noexcept { return add_rig_chain_action_; }
  [[nodiscard]] QAction* bake_rig_action() const noexcept { return bake_rig_action_; }
  [[nodiscard]] const std::array<QAction*, 29>& primitive_actions() const noexcept { return primitive_actions_; }
  [[nodiscard]] const auto& effector_actions() const noexcept { return effector_actions_; }
  [[nodiscard]] const auto& field_actions() const noexcept { return field_actions_; }

 private:
  void create();
  void populate_modifier_menu_section(QMenu& menu, vecto::core::ModifierMenuSection section);
  [[nodiscard]] QAction* modifier_menu_action(std::string_view id) const;
  [[nodiscard]] vecto::ui::windows::ProductCanvas& canvas() const { return shell_.canvas(); }
  void sync_panels() { shell_.sync_panels({}); }
  void show_status(const QString& message) { shell_.show_status(message); }

  DesktopShell& shell_;
  QWidget& window_;
  vecto::core::EditorServices& editor_;
  Hooks hooks_;
  std::vector<QMenu*> hierarchy_menus_, fx_menus_;
  std::vector<QAction*> rig_preset_actions_;  // Objects › Rig › Presets (Stage 11c), templates after a null separator
  QAction *create_artboard_action_{}, *create_material_action_{}, *create_rectangle_action_{}, *create_background_action_{}, *create_point_cloud_action_{},
      *create_paint_layer_action_{}, *create_drawing_layer_action_{}, *create_bone_action_{}, *create_spline_3d_action_{},
      *add_rig_chain_action_{}, *add_bend_target_action_{}, *remove_rig_chain_action_{}, *add_poses_action_{}, *mirror_rig_action_{}, *mirror_rig_in_place_action_{}, *make_symmetric_action_{}, *break_symmetry_action_{}, *replace_bound_artwork_action_{},
      *transfer_rig_weights_action_{},
      *mirror_rig_weights_right_action_{}, *mirror_rig_weights_left_action_{},
      *capture_bone_rest_action_{}, *reset_bone_pose_action_{}, *match_direct_action_{},
      *match_target_action_{}, *switch_to_target_action_{}, *switch_to_direct_action_{},
      *bake_rig_action_{}, *bake_rig_paths_action_{}, *bind_to_bones_action_{}, *bind_hierarchy_action_{}, *bind_mesh_action_{}, *bind_weighted_action_{}, *bind_curve_action_{}, *rebind_rig_action_{}, *reset_rig_weights_action_{}, *create_group_action_{}, *create_filter_layer_action_{},
      *create_layout_action_{}, *create_instance_action_{}, *place_artboard_action_{}, *create_pattern_action_{};
  QAction *create_point_generator_action_{}, *create_packing_action_{}, *create_circle_packing_action_{},
      *create_halftone_action_{}, *create_speed_lines_action_{}, *create_image_trace_action_{}, *create_maze_action_{},
      *create_maze_solution_action_{}, *create_puzzle_action_{}, *create_point_loom_action_{}, *create_morph_action_{}, *create_repeat_action_{}, *create_transform_action_{},
      *create_trail_action_{}, *create_particle_system_action_{}, *create_boolean_action_{},
      *create_selection_object_action_{}, *create_live_paint_action_{}, *create_dimension_action_{},
      *create_blend_action_{}, *create_cloner_action_{}, *create_automata_action_{}, *create_bend_action_{},
      *create_edge_highlight_action_{};
  std::array<QAction*, 20> additional_deformer_actions_{};
  std::array<QAction*, 25> generate_actions_{};
  std::array<QAction*, 7> growth_actions_{};
  std::array<QAction*, vecto::ui::windows::kEffectorCreationCatalog.size()> effector_actions_{};
  std::array<QAction*, vecto::ui::windows::kFieldCreationCatalog.size()> field_actions_{};
  std::array<QAction*, 29> primitive_actions_{};
};

}  // namespace vecto_desktop
