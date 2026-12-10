#pragma once
// The Vecto window with the smoke, stress, demo and diagnostic entry points.
// Compiled only into vecto-desktop-harness; a friend of VectoWindow, so the
// checks drive the real window's widgets and editor.
#include "desktop_window.hpp"
#include <QtWidgets/private/qapplication_p.h>
#include "desktop_field_interaction_smoke.hpp"
#include "vecto/core/published_frame.hpp"
#include "slice009_demo.hpp"
#include "vecto/core/base_paint.hpp"

namespace vecto_desktop {

class DesktopHarnessWindow final : public VectoWindow {
 public:
  explicit DesktopHarnessWindow(bool smoke);

  void run_path_blur_diagnostic(const QString& file);
  bool run_projected_shadow_ui_smoke();
  bool run_recursive_repeat_ui_smoke();
  void open_physics_demo(const QString& path);
  void run_hierarchy_navigation_smoke(const QString& output);
  bool run_object_manager_navigation_smoke();
  void run_motion_profile_handles_smoke(const QString& output);
  void run_editing_history_smoke();
  void run_field_interaction_smoke() { field_contract_passed_ = FieldInteractionSmoke::run(*this); }
  bool run_canvas_context_menu_smoke();
  bool run_status_notice_smoke();
  bool run_tool_shortcut_smoke();
  bool run_timeline_key_tools_smoke();
  bool run_color_key_smoke();
  // Real desktop quick-toolbar regression, including its active material resolver.
  bool run_gradient_toolbar_animation_smoke();
  bool run_grid_warp_animation_smoke();
  // Exercise the actual floating fields, rather than an inspector substitute.
  bool run_canvas_bend_animation_smoke();
  // Native A1 coverage: the rendered handles, their popup, and the drag route.
  bool run_canvas_parameter_animation_smoke();
  bool run_artistic_text_animation_smoke();
  bool run_area_text_animation_smoke();
  bool run_curve_shape_animation_smoke();
  bool run_knife_smoke();
  // A Material graph card field and Attributes fields take typed values through the real key routing.
  bool run_material_graph_typing_smoke();
  bool run_primitive_creation_smoke();
  void run_motion_path_stress(const QString& output);
  void run_halftone_stress(const QString& output);
  void run_playback_cache_stress(const QString& output);
  void run_node_graph_modeling_stress(const QString& output);
  void run_node_graph_viewer_smoke(const QString& output);
  void run_node_graph_stress(const QString& output);
  void run_particle_stress(const QString& output);
  void run_physics_connection_smoke(const QString& output);
  void run_layout_smoke(const QString& output);
  bool exercise_maze_endpoint_contract();
#ifdef _WIN32
  void run_object_manager_tag_test(const QString& output) {
    const bool passed = run_object_manager_tags_smoke();
    if (!output.isEmpty()) grab().save(output);
    if (!passed) qWarning("Object Manager tag interaction smoke failed");
    QApplication::exit(passed ? 0 : 1);
  }
  // Windows-only checks, defined inline and built only on Windows.
#include "desktop_recent_files_smoke.inc"
#include "filter_layer_smoke.inc"
#include "desktop_handle_symbols_smoke.inc"
#include "desktop_resize_modes_smoke.inc"
#include "desktop_hierarchy_animation_smoke.inc"
#include "desktop_nested_source_smoke.inc"
#include "desktop_property_flyout_smoke.inc"
#include "desktop_dock_header_smoke.inc"
#include "desktop_color_animation_smoke.inc"
#include "desktop_material_fx_smoke.inc"
#include "desktop_rgb_curves_smoke.inc"
#include "point_selection_tag_stress.inc"
#include "point_selection_tag_smoke.inc"
#include "physics_guide_desktop_smoke.inc"
#include "physics_motor_desktop_smoke.inc"
#include "physics_force_desktop_smoke.inc"
#include "desktop_image_smoke.inc"
#include "packing_desktop_smoke.inc"
#include "point_generator_desktop_smoke.inc"
#include "animation_curve_desktop_smoke.inc"
#endif

 private:
  static vecto::core::Document harness_initial_document();
  void apply_harness_startup();
  void run_pixel_selection_smoke();
  void verify_hierarchy_state_strokes(const vecto::core::Uuid& a, const vecto::core::Uuid& b);
  void setup_noise_warp_demo();
  void setup_grid_warp_demo();
  bool run_perspective_grid_smoke();
  bool run_perspective_snap_smoke(const vecto::core::Uuid& grid);
  bool run_perspective_handles_smoke(const vecto::core::Uuid& grid);
  bool run_perspective_edit_smoke();
#ifdef _WIN32
#include "extrude_ui_smoke.inc"
#include "desktop_smoke.inc"
#include "slice005_ui_smoke.inc"
#include "object_manager_tags_smoke.inc"
#include "slice006_ui_smoke.inc"
#include "primitive001_smoke.inc"
#endif

  static bool harness_argument(const char* name) {
    return QApplication::arguments().contains(QString::fromLatin1(name));
  }
  bool slice001_smoke_{harness_argument("--slice001-smoke")};
  bool slice002_smoke_{harness_argument("--slice002-smoke")};
  bool slice003_smoke_{harness_argument("--slice003-smoke")};
  bool slice004_smoke_{harness_argument("--slice004-smoke")};
  bool slice005_smoke_{harness_argument("--slice005-smoke")};
  bool slice005_contract_passed_{};
  bool slice006_smoke_{harness_argument("--slice006-smoke")};
  bool slice006_contract_passed_{};
  bool slice010_smoke_{harness_argument("--slice010-smoke")};
  bool slice011_smoke_{harness_argument("--slice011-smoke")};
  bool attribute_tabs_smoke_{harness_argument("--attribute-tabs-smoke")};
  bool primitive001_smoke_{harness_argument("--primitive001-smoke")};
  bool field_interaction_smoke_{harness_argument("--field-interaction-smoke")};
  bool field_contract_passed_{true};
  bool lifecycle_contract_passed_{true};
  bool primitive_contract_passed_{};
};

}  // namespace vecto_desktop
