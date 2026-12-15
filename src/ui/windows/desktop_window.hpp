#pragma once
// VectoWindow: the desktop shell. Member definitions live in the desktop_*.cpp
// sources listed in cmake/desktop_window_sources.cmake.
#include "color_preview_control.hpp"
#include "compact_appearance_color_control.hpp"
#include "paint_layer_controls.hpp"
#include "../system_cursor.hpp"
#include "desktop_output_includes.hpp"
#include "file_browser_dialog.hpp"
#ifdef VECTO_OTIO_EDITORIAL
#include "editorial_dialog.hpp"
#endif
#include "vecto/application/workspace.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/color/cmyk_converter.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/editor_changes.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "../numeric_field.hpp"
#include "../../renderer/native_composition_presenter.hpp"
#include "../../renderer/skia_scene_draw.hpp"
#include "product_canvas.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "artboard_manager_controls.hpp"
#include "artboard_context_menu.hpp"
#include "frame_image_export.hpp"
#include "document_thumbnails.hpp"
#include "hierarchy_tree.hpp"
#include "hierarchy_animation_menu.hpp"
#include "creation_category_button.hpp"
#include "panel_header.hpp"
#include "workspace_docks.hpp"
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QCryptographicHash>
#include <QtWidgets/QVBoxLayout>
#include "object_context_menu.hpp"
#ifdef VECTO_HAS_PHYSICS
#include "physics_menu.hpp"
#endif
#include "motion_path_evidence_platform.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "slice001_controls.hpp"
#include "slice002_controls.hpp"
#include "font_manager_window.hpp"
#include "interface_preferences.hpp"
#include "settings_window.hpp"
#include "slice003_controls.hpp"
#include "slice004_controls.hpp"
#include "generate_controls.hpp"
#include "cloner_controls.hpp"
#include "node_fx_controls.hpp"
#include "instance_controls.hpp"
#include "composition_controls.hpp"
#include "composition_commands.hpp"
#include "physics_controls.hpp"
#include "point_cloud_controls.hpp"
#include "point_generator_controls.hpp"
#include "layout_controls.hpp"
#include "point_selection_tag_controls.hpp"
#include "effector_field_controls.hpp"
#include "effector_field_creation_catalog.hpp"
#include "slice005_controls.hpp"
#include "brush_panel.hpp"
#include "file_explorer_panel.hpp"
#include "assets_panel.hpp"
#include "references_panel.hpp"
#include "swatch_drop.hpp"
#include "swatches_panel.hpp"
#include "color_panel.hpp"
#include "rail_swatch_palette.hpp"
#include "nested_boolean_interaction_regression.hpp"
#include "text_frame_move_regression.hpp"
#include "transform_overlay_regression.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "file_confirmation_dialog.hpp"
#include "command_search_popup.hpp"
#include "command_search_field.hpp"
#include "window_header.hpp"
#include "vecto_wordmark.hpp"
#include "flyout_tool_button.hpp"
#include "text_tool_flyout.hpp"
#include "alignment_preview_button.hpp"
#include "blend_mode_popup.hpp"
#include "boolean_quick_actions.hpp"
#include "pivot_quick_control.hpp"
#include "mixed_value_widgets.hpp"
#include "primitive_catalog_popup.hpp"
#include "primitive_search_aliases.hpp"
#include "timeline_panel.hpp"
#include "node_graph_viewer_canvas.hpp"
#include "animation_track_controls.hpp"
#include "motion_preset_panel.hpp"
#include "timeline_resize_handle.hpp"
#include <QtCore/QProcess>
#include "color_picker_widgets.hpp"
#include "appearance_quick_control.hpp"
#include "appearance_drag_drop.hpp"
#include "vecto/core/brush_properties.hpp"
#include "appearance_settings_popover.hpp"
#include "../desktop/status_bar.hpp"
#include "../desktop/timeline_dock.hpp"
#include "../desktop/transform_control.hpp"
#include "../desktop/tool_rail.hpp"
#include "../desktop/alignment_control.hpp"
#include "../desktop/appearance_quick_fields.hpp"
#include "../desktop/application_menus.hpp"
#include "../desktop/automation_documents.hpp"
#include "../desktop/command_palette.hpp"
#include "../desktop/context_toolbar.hpp"
#include "../desktop/creation_actions.hpp"
#include "../desktop/creation_bar.hpp"
#include "../desktop/dock_chrome.hpp"
#include "../desktop/artistic_text_bar.hpp"
#include "../desktop/attributes_panel.hpp"
#include "../desktop/gradient_context_bar.hpp"
#include "../desktop/header_bar.hpp"
#include "../desktop/project_controller.hpp"
#include "../desktop/object_manager_panel.hpp"
#include "../desktop/paint_bar.hpp"
#include "../desktop/pencil_bar.hpp"
#include "../desktop/pen_point_bar.hpp"
#include "../desktop/tween_bar.hpp"
#include "../desktop/mask_quick_bar.hpp"
#include "../desktop/field_quick_bar.hpp"
#include "../desktop/pixel_selection_bar.hpp"
#include "../desktop/fill_bar.hpp"
#include "../desktop/point_cloud_bar.hpp"
#include "../desktop/splat_mesh_actions.hpp"
#include "../desktop/shape_builder_bar.hpp"
#include "../desktop/rig_setup_button.hpp"
#include "../desktop/snap_control.hpp"
#include "noise_animation_controls.hpp"
#include "object_reference_picker.hpp"
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif
#include <algorithm>
#include <cmath>
#include "history_shortcuts.hpp"
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <unordered_map>
#include <QtGui/QCloseEvent>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtCore/QEvent>
#include <QtGui/QInputMethodEvent>
#include <QtCore/QJsonObject>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QMenu>
#include <QtCore/QModelIndex>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtGui/QResizeEvent>
#include <QtCore/QSize>
#include <QtCore/QString>
#include <QtWidgets/QWidget>
#include <functional>
namespace vecto::ui::windows { class ProofPreviewController; class BrushShelf; class LensDesignerPanel; }
namespace vecto::ui::windows { class SizePreviewPanel; class SeparationsPreviewPanel; }
namespace vecto::ui::windows { class MaterialPreviewPanel; }
namespace vecto_desktop {
using vecto::core::CanvasWidgetMode; using vecto::core::CloseChoice;
using vecto::core::Editor; using vecto::core::EditorServices; using vecto::core::PropertyEdit;
using vecto::ui::system_cursor;
using namespace vecto::ui::windows;
class ColorMixerBar;
class AutomationServer;
class DesktopHarnessWindow;
class VectoWindow : public QWidget, public DesktopShell, public DocumentFiles {
 public:
  [[nodiscard]] EditorServices& editor() noexcept override { return editor_; }
  [[nodiscard]] ProductCanvas& canvas() noexcept override { return *canvas_; }
  void show_status(const QString& message) override;
  void show_warning(const QString& message) override;
  void renderer_error(const QString& error) override;
  void sync_panels(PanelSync sync) override;
  [[nodiscard]] vecto::application::WorkspaceState& workspace() noexcept override { return workspace_; }
  void apply_layout() override;
  void persist_layout() override;
  [[nodiscard]] bool automated_session() const noexcept override { return smoke_; }
  [[nodiscard]] bool syncing() const noexcept override { return refreshing_; }
#ifndef _WIN32
  // Native Linux startup validation, independent of Windows evidence commands.
  // The harness passes its post-readiness check as smoke_check.
  void begin_linux_validation(bool smoke, QString ready_file, QString capture_file,
                              std::function<bool()> smoke_check = {});
#endif
  // Called synchronously between startup milestones; never retained by the window.
  using StartupProgress = std::function<void(const QString&)>;
  explicit VectoWindow(bool smoke, StartupProgress progress = {});
  ~VectoWindow() override;

  void show_font_manager();
  // Documents from Explorer, the command line or another Vecto launch: each opens in its
  // own tab (an already open file selects its tab), replacing an untouched Untitled start
  // project. Waits while a modal dialog is open.
  void open_launch_documents(const QStringList& files);

 protected:
  // How the window starts. The harness supplies its own document and size, and
  // syncs the panels itself once its startup document is in place.
  struct Startup final {
    bool smoke{};
    vecto::core::Document document;
    QSize size{1920, 1080};
    bool sync{true};
    StartupProgress progress{};
  };
  explicit VectoWindow(Startup startup);

#ifdef VECTO_LINKED_IMAGES
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;
#endif
  void resizeEvent(QResizeEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void inputMethodEvent(QInputMethodEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
#ifdef _WIN32
  // Documents forwarded by a second Vecto launch (launch_files.hpp).
  bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
#endif

 private:
  friend class DesktopHarnessWindow;
  friend class AutomationLifecycleSmoke;
  friend class AutomationControlsSmoke;
  friend class FieldInteractionSmoke;
  void create_widgets(const StartupProgress& progress);
  void paste_clipboard();
  void delete_selected_objects();
  void sync_panels();
  void sync_panel_values();
  void sync_primitive_draw();
  // Submits and syncs after a timeline edit; times it for the motion path stress fixture.
  void timeline_edited();
  void refresh_paint_field_context();
  void refresh_pixel_selection_context();
  // Tool context bars are built when their tool first activates (or in idle time).
  void ensure_pixel_selection_context();
  void ensure_fill_context();
  void ensure_paint_field_context();
  // Object Manager thumbnail Load Selection: Ctrl(+Shift/Alt)+click and its
  // right-click menu, while Pixel Select, Paint Brush or Fill edits a Paint Layer.
  [[nodiscard]] bool thumbnail_selection_available() const;
  void load_thumbnail_selection(vecto::core::Uuid id, Qt::KeyboardModifiers modifiers);
  bool show_thumbnail_selection_menu(vecto::core::Uuid id, QPoint global);
  void refresh_fill_context();
  void dispatch(vecto::core::CommandId command);
  bool typing_context() const;
  void track_held_key(QEvent* event);
  void focus_hovered_panel(QWidget* widget);
  void navigate_history(bool redo, QWidget* focus = nullptr);
  bool save_document(bool save_as = false);
  // UI thread, with the save snapshot: produces the Thumbnail.png bytes for a save to
  // `path` on any thread (desktop_document_files.cpp). Empty in builds without output.
  [[nodiscard]] std::function<std::string()> thumbnail_for_save(const std::filesystem::path& path);
  // Writes the prepared snapshot with its thumbnail; the worker part of every save.
  [[nodiscard]] static vecto::core::ActionResult write_save(const std::filesystem::path& path,
      const vecto::core::ProjectSaveSnapshot& snapshot, vecto::core::ProjectStorage storage,
      const std::function<std::string()>& thumbnail);
  // API lifecycle reuse of the File menu handlers (desktop_document_files.cpp): no prompts.
  [[nodiscard]] std::vector<Project> open_projects() const override;
  [[nodiscard]] std::uint64_t active_project() const override;
  [[nodiscard]] BackupScope backup_scope(std::uint64_t project) const override;
  QString save_to(const QString& file, vecto::core::ProjectStorage storage) override;
  QString open_project(const QString& file, bool as_template) override;
  QString new_project() override;
  QString activate_project(std::uint64_t id) override;
  QString close_project(std::uint64_t id) override;
  // After ProjectController::create(): opens into that project or closes it and returns to previous.
  QString open_in_created_project(const QString& file, bool as_template, int previous);
  void request_new();
  void open_document();
  void open_document(const QString& file, bool as_template = false);
  void open_explorer_file(const QString& file);
  void remember_recent_document(const QString& file);
  void populate_recent_documents(QMenu& menu);
  std::filesystem::path workspace_path() const;
  void restore_layout();
  void activate_manager_item(const QModelIndex& row);
  void refresh_artboard_activation_rows();
  void inspect_added_effect();
  void show_manager_effect_menu(const QModelIndex& row);
#ifdef VECTO_LINKED_IMAGES
  // Places linked images/video through the image controls and SVG files as native artwork.
  void place_media(const QStringList& paths, vecto::core::CreationMode mode);
#endif

  Editor editor_;
  std::unique_ptr<AutomationServer> automation_;
  vecto::application::WorkspaceState workspace_;
  HeaderBar* header_{};
  ProjectController* projects_{};
  CommandPalette* command_palette_{};
  SnapControl* snap_control_{};
  AlignmentControl* alignment_control_{};
  TransformControl* transform_control_{};
  ContextToolbar* context_{};
  PencilBar* pencil_context_{};
  PencilCleanupBar* pencil_cleanup_context_{};
  PenPointBar* pen_point_context_{};
  TweenBar* tween_context_{};
  MaskQuickBar* mask_quick_context_{};
  FieldQuickBar* field_quick_context_{};
  // A selected Gaussian Splat: Mesh Selected and Mesh All where Fill and Stroke would be.
  SplatMeshActions* splat_mesh_context_{};
  ShapeBuilderBar* shape_builder_context_{};
  PointCloudBar* point_cloud_context_{};
  PaintBar* paint_field_context_{};
  ArtisticTextBar* artistic_text_context_{};
  GradientContextBar* gradient_context_{};
  AppearanceQuickFields* quick_fields_{};
  AppearanceSettingsPopover* appearance_settings_popover_{};
  RigSetupButton* rig_setup_button_{};
  DockChrome* dock_chrome_{};
  ToolRail* tool_rail_{};
  PixelSelectionBar* pixel_selection_context_{};
  FillBar* fill_context_{};
  ColorMixerBar* color_mixer_{};  // the Paint Brush tool's mixer in the upper row
  ProductCanvas* canvas_{};
  std::shared_ptr<const vecto::core::CmykConverter> ui_cmyk_converter_;  // ICC-008, installed by sync_panels().
  std::shared_ptr<const vecto::core::InkTable> ui_ink_table_;  // Spot swatch alternates, with the converter.
  std::optional<vecto::core::CmykConversionScope> ui_cmyk_scope_;
  WorkspaceDocks* workspace_docks_{};
  ObjectManagerPanel* object_manager_{};
  AttributesPanel* attributes_panel_{};
  std::unique_ptr<ArtboardContextMenu> artboard_menu_;
  std::unique_ptr<FrameImageExport> frame_image_export_;
#ifdef VECTO_LINKED_IMAGES
  std::unique_ptr<vecto::ui::windows::DocumentThumbnails> document_thumbnails_;
#endif
  CreationBar* creation_bar_{};
  MotionPresetPanel* motion_panel_{};
  BrushPanel* brush_panel_{};
  BrushShelf* brush_shelf_{};
  FileExplorerPanel* file_explorer_{};
  ReferencesPanel* references_panel_{};
#ifdef VECTO_LINKED_IMAGES
  AssetsPanel* assets_panel_{};
#endif
  SwatchesPanel* swatches_panel_{};
  ColorPanel* color_panel_{};  // CPANEL-001 Color dock.
  SizePreviewPanel* size_preview_panel_{};  // OUTPUT-005 Size Preview dock.
  SeparationsPreviewPanel* separations_preview_panel_{};  // Separations Preview dock.
  MaterialPreviewPanel* material_preview_panel_{};  // MAT-007 3D Preview dock.
  LensDesignerPanel* lens_designer_{};  // LF-2b Lens Designer window (Edit Lens…).
  bool swatch_stroke_target_{};  // Last active Fill/Stroke target for swatch clicks.
  TimelineDock* timeline_{};
  QJsonObject* motion_path_handle_timings_{};
  std::function<void(bool)> motion_path_handle_preview_observer_;
  bool motion_path_handle_full_refresh_{};
  bool motion_path_handle_transform_full_feedback_{};
  bool motion_path_handle_full_shell_{};
  StatusBar* status_bar_{};
  // Editor changes since the last refresh that rebuilt the shell structure.
  vecto::core::EditorChangeTracker shell_changes_;
  CreationActions* creation_actions_{};
  ApplicationMenus* application_menus_{};
  QPointer<FontManagerWindow> font_manager_;
  bool font_manager_preview_owned_{};
  QString document_path_;
  // Last state written to the crash breadcrumbs.
  std::uint64_t crumb_undo_{}, crumb_redo_{}, crumb_history_{};
  QString crumb_document_;
  void record_breadcrumbs();
  bool smoke_{}; // Automated session: never prompt on close or persist the layout.
  bool refreshing_{};
  bool ime_composing_{};
  QSet<int> held_keys_;
};
}  // namespace vecto_desktop
