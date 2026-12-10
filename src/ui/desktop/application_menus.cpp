#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/image_intent.hpp"
#include "application_menus.hpp"
#include "print_controller.hpp"
#include "../windows/material_menu_actions.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"

#include "attributes_panel.hpp"
#include "creation_actions.hpp"
#include "header_bar.hpp"
#include "object_manager_panel.hpp"
#include "semantic_selection_catalog.hpp"
#include "semantic_selection_controller.hpp"
#include "../windows/scan_import.hpp"
#include "../windows/handoff_export.hpp"
#include "snap_control.hpp"
#include "compositing_precision_menu.hpp"
#include "pixel_art_menu.hpp"
#include "timeline_dock.hpp"
#include "tool_rail.hpp"
#include "view_rotation_menu.hpp"
#include "../tablet_input.hpp"
#include "../windows/about_dialog.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/character_selection_controls.hpp"
#include "../windows/color_preview_control.hpp"
#include "../windows/constraint_kind_presentation.hpp"
#include "../windows/desktop_output_includes.hpp"
#include "../windows/display_profile_monitor.hpp"
#include "../windows/editorial_dialog.hpp"
#include "../windows/hierarchy_tree.hpp"
#include "../windows/layer_3d_export_controls.hpp"
#include "../windows/layer_3d_export_jobs.hpp"
#include "../windows/history_shortcuts.hpp"
#include "../windows/object_context_menu.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "../windows/physics_menu.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/product_dialog.hpp"
#include "../windows/game_character_export_window.hpp"
#include "../windows/proof_preview_menu.hpp"
#include "../windows/settings_window.hpp"
#include "../windows/text_tool_flyout.hpp"
#include "../windows/timeline_panel.hpp"
#include "../windows/ui_icons.hpp"
#include "../windows/workspace_docks.hpp"
#include "vecto/application/workspace.hpp"
#include "vecto/core/editor.hpp"

#include <QtGui/QAction>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMenuBar>
#include <QtWidgets/QWidgetAction>

#include <utility>

namespace vecto_desktop {

using namespace vecto::ui::windows;

ApplicationMenus::ApplicationMenus(DesktopShell& shell, QWidget& window, Commands commands)
    : QObject(&window), shell_(shell), window_(window), editor_(shell.editor()), commands_(std::move(commands)) {}

QAction* ApplicationMenus::add_placeholder_action(QMenu& menu, QString text, QString object_name) {
  auto* action = menu.addAction(std::move(text));
  action->setObjectName(std::move(object_name));
  action->setProperty("placeholder", true);
  connect(action, &QAction::triggered, this, [this, action] {
    const QString message = action->text() + QStringLiteral(" is not implemented yet.");
    show_status(message);
    show_message(&window_, DialogTone::info, action->text(), message);
  });
  return action;
}

void ApplicationMenus::create(Panels window_panels) {
  panels_.emplace(window_panels);
  panels_->header.menu_bar()->clear();

  auto* file = panels_->header.menu_bar()->addMenu(QStringLiteral("File"));
  file->setObjectName(QStringLiteral("FileMenu"));
  file->setToolTipsVisible(true);
  auto* new_action = file->addAction(QStringLiteral("New"));
  new_action->setObjectName(QStringLiteral("NewDocumentMenuAction"));
  new_action->setToolTip(attribute_tooltip(new_action->objectName()));
  new_action->setShortcut(QKeySequence::New);
  connect(new_action, &QAction::triggered, this, [this] { commands_.request_new(); });
  auto* open_action = file->addAction(QStringLiteral("Open"));
  open_action->setObjectName(QStringLiteral("OpenDocumentMenuAction"));
  open_action->setToolTip(attribute_tooltip(open_action->objectName()));
  open_action->setShortcut(QKeySequence::Open);
  connect(open_action, &QAction::triggered, this, [this] { commands_.open(); });
  auto* recent = file->addMenu(QStringLiteral("Open Recent"));
  recent->setObjectName(QStringLiteral("OpenRecentMenu"));
  commands_.populate_recent_documents(*recent);
  connect(recent, &QMenu::aboutToShow, this, [this, recent] {
    commands_.populate_recent_documents(*recent);
  });
  file->addSeparator();
  auto* save_action = file->addAction(QStringLiteral("Save"));
  save_action->setObjectName(QStringLiteral("SaveDocumentMenuAction"));
  save_action->setShortcut(QKeySequence::Save);
  connect(save_action, &QAction::triggered, this, [this] { commands_.save(false); });
  auto* save_as_action = file->addAction(QStringLiteral("Save As"));
  save_as_action->setObjectName(QStringLiteral("SaveAsDocumentMenuAction"));
  save_as_action->setShortcut(QKeySequence::SaveAs);
  connect(save_as_action, &QAction::triggered, this, [this] { commands_.save(true); });
  file->addSeparator();
#ifdef VECTO_LINKED_IMAGES
  const auto open_output = [this]() -> OutputPanel* {
    if (auto* existing = window_.findChild<QDialog*>(QStringLiteral("OutputPanel"))) {
      existing->show(); existing->raise(); existing->activateWindow();
      return static_cast<OutputPanel*>(existing);
    }
    auto* output = new OutputPanel(editor_, &window_, [this]{sync_panels();}); output->show();
    return output;
  };
  auto* place = file->addAction(QStringLiteral("Place…"));
  place->setObjectName("Place"); place->setShortcut(QKeySequence("Ctrl+Shift+P"));
  place->setToolTip(attribute_tooltip(QStringLiteral("Place")));
  connect(place,&QAction::triggered,this,[this] {
    const auto paths = vecto::ui::windows::run_file_browser_files(&window_,{.mode=vecto::ui::windows::FileBrowserMode::open_many,
        .title=QStringLiteral("Place"),.filters=vecto::ui::windows::ImageControls::filter(true)});
    if (!paths.empty()) commands_.place(paths, vecto::core::CreationMode::normal);
  });
#else
  add_placeholder_action(*file, QStringLiteral("Place (codec unavailable)"), QStringLiteral("PlacePlaceholder"));
#endif
#ifdef VECTO_OTIO_EDITORIAL
  auto* editorial = file->addMenu(QStringLiteral("OpenTimelineIO"));
  editorial->setObjectName("OpenTimelineIOMenu");
  editorial->setToolTipsVisible(true);
  editorial->menuAction()->setToolTip(attribute_tooltip(QStringLiteral("OpenTimelineIOMenu")));
  auto* import_otio = editorial->addAction(QStringLiteral("Import…"));
  import_otio->setObjectName("ImportOpenTimelineIO");
  import_otio->setToolTip(attribute_tooltip(QStringLiteral("ImportOpenTimelineIO")));
  connect(import_otio,&QAction::triggered,this,[this] {
    if (import_editorial_dialog(editor_,&window_)) { canvas().frame_selected(1); sync_panels(); }
  });
  auto* export_otio = editorial->addAction(QStringLiteral("Export Editable…"));
  export_otio->setObjectName("ExportEditableOpenTimelineIO");
  export_otio->setToolTip(attribute_tooltip(QStringLiteral("ExportEditableOpenTimelineIO")));
  connect(export_otio,&QAction::triggered,this,[this] { (void)export_editorial_dialog(editor_,&window_); });
#endif
  // File > Export 3D Layer (alembic.md 14): the selected (or enclosing) 3D Layer as Alembic,
  // with the settings of its Export tab.
  auto* export_layer_3d = file->addAction(QStringLiteral("Export 3D Layer…"));
  export_layer_3d->setObjectName(QStringLiteral("ExportLayer3D"));
  export_layer_3d->setToolTip(attribute_tooltip(export_layer_3d->objectName()));
  connect(file, &QMenu::aboutToShow, export_layer_3d, [this, export_layer_3d] {
    export_layer_3d->setEnabled(vecto::ui::windows::layer_3d_export_available() &&
                                vecto::ui::windows::layer_3d_export_target(editor_).has_value());
  });
  connect(export_layer_3d, &QAction::triggered, this, [this] {
    const auto layer = vecto::ui::windows::layer_3d_export_target(editor_);
    if (!layer) return shell_.show_warning(QStringLiteral("Select a 3D Layer to export"));
    if (const auto error = vecto::ui::windows::run_layer_3d_export(editor_, *layer, &window_); !error.isEmpty())
      shell_.show_warning(error);
    sync_panels();
  });
#ifdef VECTO_LINKED_IMAGES
  auto* cels = file->addMenu(QStringLiteral("Cel Animation && XSheet"));
  cels->setObjectName("CelAnimationMenu");
  cels->setToolTipsVisible(true);
  cels->menuAction()->setToolTip(attribute_tooltip(QStringLiteral("CelAnimationMenu")));
  auto* import_scans = cels->addAction(QStringLiteral("Import Scans…"));
  import_scans->setObjectName("ImportScans");
  import_scans->setToolTip(attribute_tooltip(QStringLiteral("ImportScans")));
  connect(import_scans,&QAction::triggered,this,[this] {
    if (vecto::ui::windows::import_scans(editor_, &window_)) {
      panels_->attributes.image_controls()->refresh(); canvas().submit_scene(); sync_panels();
    }
  });
  auto* exposure_sheet = cels->addAction(QStringLiteral("Export Exposure Sheet…"));
  exposure_sheet->setObjectName("ExportExposureSheet");
  exposure_sheet->setToolTip(attribute_tooltip(QStringLiteral("ExportExposureSheet")));
  connect(exposure_sheet,&QAction::triggered,this,[this] { (void)vecto::ui::windows::export_exposure_sheet(editor_, &window_); });
  auto* layers = cels->addAction(QStringLiteral("Export Layers and Cels…"));
  layers->setObjectName("ExportLayersAndCels");
  layers->setToolTip(attribute_tooltip(QStringLiteral("ExportLayersAndCels")));
  connect(layers,&QAction::triggered,this,[this,open_output] { vecto::ui::windows::export_layers_and_cels(editor_, &window_, open_output); });
#ifdef VECTO_SCREEN_RECORDING
  auto* recording = file->addMenu(QStringLiteral("Screen Recording"));
  recording->setObjectName("ScreenRecordingMenu");
  recording->setToolTipsVisible(true);
  recording->menuAction()->setToolTip(attribute_tooltip(QStringLiteral("ScreenRecordingMenu")));
  install_recording_actions(recording, &window_, [this](const QString& path) {
    panels_->attributes.image_controls()->place_paths({path}, vecto::core::CreationMode::normal);
  });
  for (auto* action : recording->actions())
    action->setToolTip(attribute_tooltip(action->objectName()));
#endif
#endif
  file->addSeparator();
  auto* print = file->addAction(QStringLiteral("Print…"));
  print->setObjectName(QStringLiteral("PrintWindowAction"));
  print->setToolTip(attribute_tooltip(QStringLiteral("PrintWindowAction")));
  print->setShortcut(QKeySequence::Print);
  connect(print, &QAction::triggered, this, [this] { show_print_window(editor_, window_); });
  auto* exit_action = file->addAction(QStringLiteral("Exit"));
  exit_action->setObjectName(QStringLiteral("ExitMenuAction"));
  exit_action->setShortcut(QKeySequence::Quit);
  connect(exit_action, &QAction::triggered, &window_, &QWidget::close);

  auto* edit = panels_->header.menu_bar()->addMenu(QStringLiteral("Edit"));
  edit->setObjectName(QStringLiteral("EditMenu"));
  edit->setToolTipsVisible(true);
  undo_action_ = edit->addAction(QStringLiteral("Undo"));
  undo_action_->setObjectName(QStringLiteral("UndoMenuAction"));
  undo_action_->setShortcut(QKeySequence::Undo);
  connect(undo_action_, &QAction::triggered, this, [this] {
    commands_.navigate_history(false);
  });
  redo_action_ = edit->addAction(QStringLiteral("Redo"));
  redo_action_->setObjectName(QStringLiteral("RedoMenuAction"));
  redo_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
  connect(edit, &QMenu::aboutToShow, this, [this] {
    auto* field = QApplication::focusWidget();
    undo_action_->setEnabled(editor_.session.undo_size() != 0 || editor_.session.transaction_active() ||
        editor_.session.text_edit().has_value() || local_text_history(field, false, false));
    redo_action_->setEnabled(editor_.session.redo_size() != 0 || local_text_history(field, true, false));
  });
  connect(redo_action_, &QAction::triggered, this, [this] {
    commands_.navigate_history(true);
  });
  edit->addSeparator();
  auto* cut = edit->addAction(QStringLiteral("Cut"));
  cut->setObjectName(QStringLiteral("CutMenuAction"));
  cut->setToolTip(attribute_tooltip(QStringLiteral("CutMenuAction")));
  cut->setShortcut(QKeySequence::Cut);
  auto* copy = edit->addAction(ui_icon(u"copy", {16, 16}), QStringLiteral("Copy"));
  copy->setObjectName(QStringLiteral("CopyObjectsMenuAction"));
  copy->setToolTip(attribute_tooltip(QStringLiteral("CopyObjectsMenuAction")));
  copy->setShortcut(QKeySequence::Copy);
  auto* paste = edit->addAction(ui_icon(u"clipboard-paste", {16, 16}), QStringLiteral("Paste"));
  paste->setObjectName(QStringLiteral("PasteObjectsMenuAction"));
  paste->setToolTip(attribute_tooltip(QStringLiteral("PasteObjectsMenuAction")));
  paste->setShortcut(QKeySequence::Paste);
  for (auto* action : {cut, copy, paste}) {
    action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    canvas().addAction(action);
    panels_->object_manager.tree()->addAction(action);
  }
  // With a pixel selection under a pixel tool, Cut and Copy take pixels; otherwise objects.
  connect(cut, &QAction::triggered, this, [this] {
    if (commands_.typing() || canvas().copy_selected_pixels(true)) return;
    if (copy_selected_objects(editor_)) commands_.delete_selection();
  });
  connect(copy, &QAction::triggered, this, [this] {
    if (!commands_.typing() && !canvas().copy_selected_pixels(false)) copy_selected_objects(editor_);
  });
  connect(paste, &QAction::triggered, this, [this] { commands_.paste(); });
  auto* release = edit->addAction(QStringLiteral("Release"));
  release->setObjectName(QStringLiteral("ReleaseSelection"));
  release->setToolTip(attribute_tooltip(QStringLiteral("ReleaseSelection")));
  connect(release, &QAction::triggered, this, [this] {
    if (commands_.typing()) return;
    const auto result = editor_.hierarchy.release_selected_modifiers(true);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else { canvas().submit_scene(); sync_panels(); }
  });
  edit->addSeparator();
  delete_action_ = edit->addAction(QStringLiteral("Delete"));
  delete_action_->setObjectName(QStringLiteral("DeleteObjectsMenuAction"));
  delete_action_->setShortcut(QKeySequence::Delete);
  delete_action_->setShortcutContext(Qt::WidgetShortcut);
  connect(delete_action_, &QAction::triggered, this, [this] { commands_.delete_selection(); });
  convert_action_ = edit->addAction(QStringLiteral("Convert to Curves"));
  convert_action_->setObjectName(QStringLiteral("ConvertToCurvesMenuAction"));
  connect(convert_action_, &QAction::triggered, &canvas(),
          &ProductCanvas::convert_selection_to_curves);
  convert_glyphs_action_ = edit->addAction(QStringLiteral("Convert Glyphs to Curves"));
  convert_glyphs_action_->setObjectName(QStringLiteral("ConvertGlyphsToCurvesMenuAction"));
  connect(convert_glyphs_action_, &QAction::triggered, &canvas(),
          &ProductCanvas::convert_selection_glyphs_to_curves);
  merge_curves_action_ = edit->addAction(QStringLiteral("Merge Curves"));
  merge_curves_action_->setObjectName(QStringLiteral("MergeCurvesMenuAction"));
  connect(merge_curves_action_, &QAction::triggered, &canvas(),
          &ProductCanvas::merge_selected_curves);
  // Rasterize replaces the selection; Rasterize Copy (the same chord plus Alt)
  // keeps the sources, like Alt-drag duplication.
  const auto add_rasterize = [&](QString label, QString object_name, QKeySequence shortcut, bool keep_source) {
    auto* action = edit->addAction(label);
    action->setObjectName(object_name);
    action->setShortcut(shortcut);
    action->setToolTip(keep_source ? QStringLiteral("Add Paint Layers of the selection's current frame, effects baked, above the intact sources")
                                   : QStringLiteral("Replace the selection with Paint Layers of its current frame, effects baked"));
    connect(action, &QAction::triggered, this, [this, keep_source] {
      if (commands_.typing()) return;
      const auto result = vecto::ui::windows::rasterize_selection(editor_, keep_source);
      if (!result.ok) { shell_.show_warning(QString::fromStdString(result.message)); return; }
      canvas().submit_scene();
      sync_panels();
    });
    return action;
  };
  rasterize_action_ = add_rasterize(QStringLiteral("Rasterize"), QStringLiteral("RasterizeMenuAction"),
                                    QKeySequence(QStringLiteral("Ctrl+Shift+B")), false);
  rasterize_copy_action_ = add_rasterize(QStringLiteral("Rasterize Copy"), QStringLiteral("RasterizeCopyMenuAction"),
                                         QKeySequence(QStringLiteral("Ctrl+Alt+Shift+B")), true);
  apply_scale_action_ = edit->addAction(QStringLiteral("Apply Scale"));
  apply_scale_action_->setObjectName(QStringLiteral("ApplyScaleMenuAction"));
  apply_scale_action_->setToolTip(vecto::ui::windows::attribute_tooltip(QStringLiteral("canvas.selection.apply_scale")));
  connect(apply_scale_action_, &QAction::triggered, this, [this] {
    if (commands_.typing()) return;
    const auto result = vecto::ui::windows::apply_scale(editor_);
    if (!result.ok) { shell_.show_warning(QString::fromStdString(result.message)); return; }
    canvas().submit_scene();
    sync_panels();
  });
  auto* trim = edit->addMenu(QStringLiteral("Trim"));
  trim->setObjectName(QStringLiteral("TrimMenu"));
  trim->setToolTipsVisible(true);
  const auto add_trim = [&](QString label, QString object_name, QString help, bool all, vecto::core::TrimBounds bounds) {
    auto* action = trim->addAction(label);
    action->setObjectName(object_name);
    action->setToolTip(vecto::ui::windows::attribute_action_tooltip(help));
    connect(trim, &QMenu::aboutToShow, action, [this, action, all] {
      action->setEnabled(vecto::ui::windows::can_trim(editor_, all));
    });
    connect(action, &QAction::triggered, this, [this, all, bounds] {
      if (commands_.typing()) return;
      const auto targets = all ? vecto::core::trim_targets(editor_.session.document()) : editor_.session.selection().ordered;
      const auto report = vecto::ui::windows::trim_objects(editor_, targets, bounds);
      const auto message = QString::fromStdString(report.result.message);
      if (!report.result.ok) { shell_.show_warning(message); return; }
      canvas().submit_scene();
      sync_panels();
      const bool attention = std::ranges::any_of(report.skipped, [](const auto& skip) { return skip.code != "hidden"; });
      if (attention) shell_.show_warning(message);
      else shell_.show_status(message);
    });
  };
  add_trim(QStringLiteral("Selected to Artboard"), QStringLiteral("TrimSelectedToArtboardMenuAction"),
           QStringLiteral("edit.trim.selected_artboard"), false, vecto::core::TrimBounds::artboard);
  add_trim(QStringLiteral("Selected to Bleed"), QStringLiteral("TrimSelectedToBleedMenuAction"),
           QStringLiteral("edit.trim.selected_bleed"), false, vecto::core::TrimBounds::bleed);
  trim->addSeparator();
  add_trim(QStringLiteral("All to Artboard"), QStringLiteral("TrimAllToArtboardMenuAction"),
           QStringLiteral("edit.trim.all_artboard"), true, vecto::core::TrimBounds::artboard);
  add_trim(QStringLiteral("All to Bleed"), QStringLiteral("TrimAllToBleedMenuAction"),
           QStringLiteral("edit.trim.all_bleed"), true, vecto::core::TrimBounds::bleed);
  auto* resize_artboard = edit->addMenu(QStringLiteral("Resize Artboard"));
  resize_artboard->setObjectName(QStringLiteral("ResizeArtboardMenu"));
  resize_artboard->setToolTipsVisible(true);
  const auto add_fit = [&](QString label, QString object_name, QString help, bool all) {
    auto* action = resize_artboard->addAction(label);
    action->setObjectName(object_name);
    action->setToolTip(vecto::ui::windows::attribute_action_tooltip(help));
    connect(resize_artboard, &QMenu::aboutToShow, action, [this, action, all] {
      const auto& session = editor_.session;
      const auto* board = session.document().find_artboard(session.active_artboard_id());
      const bool has_targets = all ? board && !board->children.empty() : !session.selection().ordered.empty();
      action->setEnabled(has_targets && !session.text_edit());
    });
    connect(action, &QAction::triggered, this, [this, all] {
      if (commands_.typing()) return;
      const auto result = all ? editor_.artboards.fit_artboard_to_all() : editor_.artboards.fit_artboard_to_selection();
      if (!result.ok) { shell_.show_warning(QString::fromStdString(result.message)); return; }
      canvas().submit_scene();
      sync_panels();
      if (!result.message.empty()) shell_.show_status(QString::fromStdString(result.message));
    });
  };
  add_fit(QStringLiteral("To Selected"), QStringLiteral("ResizeArtboardToSelectedMenuAction"),
          QStringLiteral("edit.resize_artboard.selected"), false);
  add_fit(QStringLiteral("To All"), QStringLiteral("ResizeArtboardToAllMenuAction"),
          QStringLiteral("edit.resize_artboard.all"), true);
  edit->addSeparator();
  // Document editing profile: new colors and color controls use it; existing
  // colors keep their tagged interpretation, so the artwork does not change.
  auto* color_profile = edit->addMenu(QStringLiteral("Document Color Profile"));
  color_profile->setObjectName(QStringLiteral("DocumentColorProfileMenu"));
  color_profile->setToolTipsVisible(true);
  auto* color_profiles = new QActionGroup(color_profile);
  for (const auto profile : vecto::core::kColorProfiles) {
    const auto label = vecto::core::color_profile_label(profile);
    auto* action = color_profile->addAction(QString::fromLatin1(label.data(), static_cast<qsizetype>(label.size())));
    action->setObjectName(QStringLiteral("DocumentColorProfile_") +
                          QString::fromLatin1(vecto::core::color_profile_name(profile).data()));
    action->setCheckable(true);
    action->setActionGroup(color_profiles);
    action->setToolTip(QStringLiteral("Edit new colors in this profile. Existing colors keep their appearance."));
    connect(action, &QAction::triggered, this, [this, profile] {
      const auto result = editor_.colors.set_document_color_profile(profile);
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      sync_panels();
    });
  }
  connect(color_profile, &QMenu::aboutToShow, this, [this, color_profiles] {
    const auto current = editor_.session.document().color.color_profile();
    const auto actions = color_profiles->actions();
    for (std::size_t index = 0; index < vecto::core::kColorProfiles.size(); ++index)
      actions[static_cast<qsizetype>(index)]->setChecked(vecto::core::kColorProfiles[index] == current);
    const bool idle = !editor_.session.transaction_active() && !editor_.session.text_edit().has_value();
    for (auto* action : actions) action->setEnabled(idle);
  });
  // Assign keeps RGB numbers (appearance may change); Convert keeps appearance.
  // Both apply to document-owned colors and color keys, then set the editing profile.
  for (const auto change : {vecto::core::ColorProfileChange::assign, vecto::core::ColorProfileChange::convert}) {
    const bool assign = change == vecto::core::ColorProfileChange::assign;
    auto* menu = edit->addMenu(assign ? QStringLiteral("Assign Profile") : QStringLiteral("Convert to Profile"));
    menu->setObjectName(assign ? QStringLiteral("AssignColorProfileMenu") : QStringLiteral("ConvertColorProfileMenu"));
    menu->setToolTipsVisible(true);
    for (const auto profile : vecto::core::kColorProfiles) {
      const auto label = vecto::core::color_profile_label(profile);
      auto* action = menu->addAction(QString::fromLatin1(label.data(), static_cast<qsizetype>(label.size())));
      action->setObjectName((assign ? QStringLiteral("AssignColorProfile_") : QStringLiteral("ConvertColorProfile_")) +
                            QString::fromLatin1(vecto::core::color_profile_name(profile).data()));
      action->setToolTip(assign
          ? QStringLiteral("Reinterpret every document color and color key in this profile, keeping RGB numbers. Placed images are unaffected.")
          : QStringLiteral("Convert every document color and color key to this profile, preserving appearance without clipping. Placed images are unaffected."));
      connect(action, &QAction::triggered, this, [this, profile, change] {
        const auto result = editor_.colors.change_document_color_profile(profile, change);
        if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
        sync_panels();
      });
    }
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
      const bool idle = !editor_.session.transaction_active() && !editor_.session.text_edit().has_value();
      for (auto* action : menu->actions()) action->setEnabled(idle);
    });
  }
  // Document blend-mode space: the domain of every blend-mode formula.
  auto* blend_space = edit->addMenu(QStringLiteral("Blend Mode Space"));
  blend_space->setObjectName(QStringLiteral("BlendModeSpaceMenu"));
  blend_space->setToolTipsVisible(true);
  auto* blend_spaces = new QActionGroup(blend_space);
  for (const auto space : vecto::core::kBlendModeSpaces) {
    const auto label = vecto::core::blend_mode_space_label(space);
    auto* action = blend_space->addAction(QString::fromLatin1(label.data(), static_cast<qsizetype>(label.size())));
    action->setObjectName(QStringLiteral("BlendModeSpace_") +
                          QString::fromLatin1(vecto::core::blend_mode_space_name(space).data()));
    action->setCheckable(true);
    action->setActionGroup(blend_spaces);
    action->setToolTip(space == vecto::core::BlendModeSpace::perceptual
        ? QStringLiteral("Blend modes compute on sRGB-encoded colors, matching design tools and browsers.")
        : QStringLiteral("Blend modes compute on linear-light colors, like compositing applications."));
    connect(action, &QAction::triggered, this, [this, space] {
      const auto result = editor_.colors.set_blend_mode_space(space);
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      sync_panels();
    });
  }
  connect(blend_space, &QMenu::aboutToShow, this, [this, blend_spaces] {
    const auto current = editor_.session.document().color.blend_mode_space();
    const auto actions = blend_spaces->actions();
    for (std::size_t index = 0; index < vecto::core::kBlendModeSpaces.size(); ++index)
      actions[static_cast<qsizetype>(index)]->setChecked(vecto::core::kBlendModeSpaces[index] == current);
    const bool idle = !editor_.session.transaction_active() && !editor_.session.text_edit().has_value();
    for (auto* action : actions) action->setEnabled(idle);
  });
  add_compositing_precision_menu(*edit, editor_, [this](const vecto::core::ActionResult& result) {
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    sync_panels();
  });
  edit->addSeparator();
  auto* settings = edit->addAction(QStringLiteral("Settings…"));
  settings->setObjectName(QStringLiteral("SettingsMenuAction"));
  settings->setToolTip(QStringLiteral("Preferences: Interface, Theme, Memory & Cache, Video, Auto-save & Backups, Python & MCP, Hotkeys, Rigging"));
  connect(settings, &QAction::triggered, this,
      [this, settings_window = QPointer<SettingsWindow>{}]() mutable {
    if (!settings_window) {
      settings_window = new SettingsWindow(&window_, [this] {
        const auto session = editor_.timeline.playback_session(); return session ? session->id : 0;
      });
      settings_window->setAttribute(Qt::WA_DeleteOnClose);
    }
    settings_window->show();
    settings_window->raise();
    settings_window->activateWindow();
  });

  auto* select = panels_->header.menu_bar()->addMenu(QStringLiteral("Select"));
  add_selection_object_creation(*select, editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); });
  add_character_selection_creation(*select, editor_,
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); });
  auto* point_tag = select->addAction(QStringLiteral("Create Point Selection Tag"));
  point_tag->setObjectName(QStringLiteral("CreatePointSelectionTagAction"));
  point_tag->setToolTip(QStringLiteral("Save selected anchors on one authored Curve. Handles and generated results are unsupported."));
  connect(point_tag, &QAction::triggered, this, [this] {
    const auto result = editor_.point_tags.create_point_selection_tag();
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else { canvas().submit_scene(); sync_panels(); }
  });
  select->addSeparator();
  select->setObjectName(QStringLiteral("SelectMenu"));
  auto* select_all = select->addAction(QStringLiteral("Select All"));
  select_all->setObjectName(QStringLiteral("SelectAllMenuAction"));
  select_all->setShortcut(QKeySequence::SelectAll);
  select_all->setToolTip(attribute_tooltip(select_all->objectName()));
  connect(select_all, &QAction::triggered, this, [this] {
    if (commands_.typing()) return;
    const auto* focus = QApplication::focusWidget();
    const auto* tree = panels_->object_manager.tree();
    const bool objects_focused = focus && (focus == tree || tree->isAncestorOf(focus));
    if (!objects_focused && canvas().select_components(ProductCanvas::ComponentSelectionAction::all)) return;
    std::vector<vecto::core::Uuid> ids;
    const auto append = [this, &ids](auto&& self, const vecto::core::Uuid& id) -> void {
      ids.push_back(id);
      if (const auto* children = editor_.session.document().children_of(id))
        for (const auto& child : *children) self(self, child);
    };
    if (const auto* board = editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
      for (const auto& root : board->children) append(append, root);
    (void)editor_.session.set_selection(std::move(ids));
    canvas().submit_scene(); sync_panels();
  });
  select->setToolTipsVisible(true);
  auto* invert = select->addAction(QStringLiteral("Invert Selection"));
  invert->setObjectName(QStringLiteral("InvertSelectionMenuAction"));
  invert->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+I")));
  invert->setToolTip(attribute_tooltip(QStringLiteral("InvertSelectionMenuAction")));
  connect(invert, &QAction::triggered, this, [this] {
    if (commands_.typing()) return;
    const auto* focus = QApplication::focusWidget();
    const auto* tree = panels_->object_manager.tree();
    const bool objects_focused = focus && (focus == tree || tree->isAncestorOf(focus));
    if (!objects_focused && canvas().select_components(ProductCanvas::ComponentSelectionAction::invert)) return;
    const auto selected = editor_.session.selection().ordered;
    std::vector<vecto::core::Uuid> ids;
    const auto append = [this, &ids, &selected](auto&& self, const vecto::core::Uuid& id) -> void {
      if (std::ranges::find(selected, id) == selected.end()) ids.push_back(id);
      if (const auto* children = editor_.session.document().children_of(id))
        for (const auto& child : *children) self(self, child);
    };
    if (const auto* board = editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
      for (const auto& root : board->children) append(append, root);
    (void)editor_.session.set_selection(std::move(ids));
    canvas().submit_scene(); sync_panels();
  });
  auto* pattern = select->addAction(QStringLiteral("Pattern Select…"));
  pattern->setObjectName(QStringLiteral("PointPatternSelectionAction"));
  pattern->setToolTip(attribute_tooltip(QStringLiteral("point_pattern.open")));
  connect(pattern, &QAction::triggered, this, [this] {
    if (!commands_.typing()) canvas().show_pattern_selection();
  });
  auto* deselect = select->addAction(QStringLiteral("Deselect All"));
  deselect->setObjectName(QStringLiteral("DeselectAllMenuAction"));
  deselect->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+A")));
  deselect->setToolTip(attribute_tooltip(deselect->objectName()));
  connect(deselect, &QAction::triggered, this, [this] {
    if (commands_.typing()) return;
    const auto* focus = QApplication::focusWidget();
    const auto* tree = panels_->object_manager.tree();
    const bool objects_focused = focus && (focus == tree || tree->isAncestorOf(focus));
    if (!objects_focused && canvas().select_components(ProductCanvas::ComponentSelectionAction::none)) return;
    (void)editor_.session.clear_selection(); canvas().submit_scene(); sync_panels();
  });

  select->addSeparator();
  auto* semantic_selection = new SemanticSelectionController(shell_, *panels_->object_manager.tree(), panels_->swatches, this);
  semantic_selection_menu(*select, this, [semantic_selection](vecto::core::SemanticCondition condition) {
    semantic_selection->start(std::move(condition));
  });

  auto* create = panels_->header.menu_bar()->addMenu(QStringLiteral("Create"));
  create->setObjectName(QStringLiteral("CreateMenu"));
  create->addAction(panels_->creation.create_artboard_action());
  create->addAction(panels_->creation.create_material_action());
  create->setToolTipsVisible(true);
  auto* tracking = create->addAction(QStringLiteral("Motion Tracker"));
  tracking->setObjectName("tracking.create");
  const auto update_tracking = [this, tracking] {
    const auto selected = editor_.session.selection().primary;
    const auto* image = selected ? editor_.session.document().raster.find_image(*selected) : nullptr;
    tracking->setEnabled(image && image->video);
    tracking->setToolTip(image && image->video ? QStringLiteral("Create or select this video's Motion Tracker child") :
        QStringLiteral("Select a video to create its Motion Tracker"));
  };
  update_tracking(); connect(create, &QMenu::aboutToShow, this, update_tracking);
  connect(tracking, &QAction::triggered, this, [this] {
    if (const auto selected = editor_.session.selection().primary) {
      const auto result = editor_.tracking.create(*selected);
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      canvas().submit_scene(); sync_panels();
    }
  });
  create->addSeparator();
  auto* objects = create->addMenu(QStringLiteral("Objects"));
  objects->setObjectName(QStringLiteral("CreateObjectsMenu"));
  panels_->creation.populate_objects_menu(*objects);
  auto* modifiers = create->addMenu(QStringLiteral("Modifiers"));
  modifiers->setObjectName(QStringLiteral("CreateModifiersMenu"));
  panels_->creation.populate_modifiers_menu(*modifiers);
  auto* generators = create->addMenu(QStringLiteral("Generators"));
  generators->setObjectName(QStringLiteral("CreateGeneratorsMenu"));
  panels_->creation.populate_generators_menu(*generators);
  create->addSeparator();
  auto* effectors = create->addMenu(QStringLiteral("Effectors"));
  effectors->setObjectName(QStringLiteral("CreateEffectorsMenu"));
  for (auto* action : panels_->creation.effector_actions()) effectors->addAction(action);
  auto* fields = create->addMenu(QStringLiteral("Fields"));
  fields->setObjectName(QStringLiteral("CreateFieldsMenu"));
  panels_->creation.populate_fields_menu(*fields);
  create->addSeparator();
  auto* fx = create->addMenu(QStringLiteral("FX"));
  fx->setObjectName(QStringLiteral("CreateFxMenu"));
  panels_->creation.populate_fx_menu(*fx, QString{}, QStringLiteral("Create"));

#ifdef VECTO_LINKED_IMAGES
  auto* render_menu = panels_->header.menu_bar()->addMenu(QStringLiteral("Render"));
  render_menu->setObjectName("RenderMenu");
  render_menu->setToolTipsVisible(true);
  auto* output_settings = render_menu->addAction(QStringLiteral("Render Settings…"));
  output_settings->setObjectName("RenderSettings");
  output_settings->setToolTip(attribute_tooltip(QStringLiteral("RenderSettings")));
  connect(output_settings,&QAction::triggered,this,open_output);
  for (const bool queue : {false, true}) {
    auto* action = render_menu->addAction(queue ? QStringLiteral("Add to Render Queue") : QStringLiteral("Render"));
    action->setObjectName(queue ? QStringLiteral("AddToRenderQueue") : QStringLiteral("StartRender"));
    action->setToolTip(attribute_tooltip(action->objectName()));
    connect(action, &QAction::triggered, this, [this, open_output, queue] {
      if (!commands_.typing()) open_output()->request_render(queue);
    });
  }
  auto* burn_in = render_menu->addAction(QStringLiteral("Add Review Burn-in"));
  burn_in->setObjectName("AddReviewBurnIn");
  burn_in->setToolTip(attribute_tooltip(QStringLiteral("AddReviewBurnIn")));
  connect(burn_in,&QAction::triggered,this,[this] {
    if (vecto::ui::windows::add_review_burn_in(editor_, &window_)) { canvas().submit_scene(); sync_panels(); }
  });
  add_pixel_art_menu(*render_menu, window_, editor_, [this](const vecto::core::ActionResult& result) {
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    sync_panels();
  });
  // GAME-004: Export Game Character (game_character_export_window.hpp).
  render_menu->addSeparator();
  auto* game_character = render_menu->addAction(QStringLiteral("Export Game Character…"));
  game_character->setObjectName(QStringLiteral("ExportGameCharacter"));
  game_character->setToolTip(attribute_tooltip(QStringLiteral("ExportGameCharacter")));
  connect(game_character, &QAction::triggered, this, [this] {
    using vecto::ui::windows::GameCharacterExportWindow;
    auto* window = static_cast<GameCharacterExportWindow*>(
        window_.findChild<QDialog*>(QStringLiteral("GameCharacterExportWindow")));
    if (!window) {
      window = new GameCharacterExportWindow(editor_, &window_, [this](vecto::core::Uuid id) {
        const auto finished = canvas().finish_text_edit_for_external_action();
        if (!finished.ok) { shell_.show_warning(QString::fromStdString(finished.message)); return; }
        const auto selected = editor_.session.select(id, vecto::core::SelectionGesture::replace);
        if (!selected.ok) { shell_.show_warning(QString::fromStdString(selected.message)); return; }
        canvas().submit_scene();
        sync_panels();
        if (const auto row = panels_->object_manager.tree()->rowIndex(QString::fromStdString(id.text())); row.isValid()) {
          for (auto parent = row.parent(); parent.isValid(); parent = parent.parent())
            panels_->object_manager.tree()->setExpanded(parent, true);
          panels_->object_manager.tree()->scrollTo(row, QAbstractItemView::PositionAtCenter);
        }
      });
    } else {
      window->reopen();
    }
    window->show();
    window->raise();
    window->activateWindow();
  });
#endif
  auto* view = panels_->header.menu_bar()->addMenu(QStringLiteral("View"));
  view->setObjectName(QStringLiteral("ViewMenu"));
  auto* frame_selected = view->addAction(QStringLiteral("Frame Selected"));
  frame_selected->setObjectName(QStringLiteral("FrameSelected"));
  frame_selected->setShortcut(QKeySequence(Qt::Key_F));
  connect(frame_selected, &QAction::triggered, this, [this] {
    if (commands_.typing()) return;
    auto& manager = panels_->object_manager;
    const auto* hovered = QApplication::widgetAt(vecto::ui::TabletInput::cursor_position());
    if (hovered && (hovered == &manager || manager.isAncestorOf(hovered))) manager.frame_selection();
    else canvas().frame_selected();
  });
  auto* fit_canvas = view->addAction(QStringLiteral("Zoom to Fit Canvas"));
  fit_canvas->setObjectName(QStringLiteral("ZoomFitCanvas"));
  connect(fit_canvas, &QAction::triggered, this, [this] { canvas().fit_canvas(); });
  auto* actual_size = view->addAction(QStringLiteral("Zoom to 100%"));
  actual_size->setObjectName(QStringLiteral("Zoom100"));
  connect(actual_size, &QAction::triggered, this, [this] { canvas().set_zoom_scale(canvas().zoom_readout_unit()); });
  add_view_rotation_actions(*view, canvas(), [this] { return commands_.typing(); });
  view->addSeparator();
  // OUTPUT-005: see artwork as a raster render setting delivers it.
  view->setToolTipsVisible(true);
  auto* pixel_preview = view->addAction(QStringLiteral("Pixel Preview"));
  pixel_preview->setObjectName(QStringLiteral("PixelPreview"));
  pixel_preview->setCheckable(true);
  pixel_preview->setChecked(canvas().pixel_preview_visible());
  pixel_preview->setToolTip(attribute_tooltip(QStringLiteral("PixelPreview")));
  connect(pixel_preview, &QAction::toggled, this,
          [this](bool enabled) { canvas().set_pixel_preview_visible(enabled); });
  connect(view, &QMenu::aboutToShow, this, [this, pixel_preview] {
    const QSignalBlocker block(pixel_preview);
    pixel_preview->setChecked(canvas().pixel_preview_visible());
  });
  // MAT-004: ghosted copies around seamless artboards, to check their seams.
  auto* tile_repeats = view->addAction(QStringLiteral("Show Tile Repeats"));
  tile_repeats->setObjectName(QStringLiteral("ShowTileRepeats"));
  tile_repeats->setCheckable(true);
  tile_repeats->setToolTip(attribute_tooltip(QStringLiteral("ShowTileRepeats")));
  canvas().set_tile_repeats_visible(QSettings().value(QStringLiteral("view/showTileRepeats"), false).toBool());
  tile_repeats->setChecked(canvas().tile_repeats_visible());
  connect(tile_repeats, &QAction::toggled, this, [this](bool visible) {
    QSettings().setValue(QStringLiteral("view/showTileRepeats"), visible);
    canvas().set_tile_repeats_visible(visible);
  });
  view->addSeparator();
  auto* guides = view->addMenu(QStringLiteral("Guides"));
  guides->setObjectName(QStringLiteral("GuidesMenu"));
  guides->setToolTipsVisible(true);
  auto* field_heat_map = guides->addAction(QStringLiteral("Field Heat Map"));
  field_heat_map->setObjectName(QStringLiteral("FieldHeatMap"));
  field_heat_map->setCheckable(true);
  field_heat_map->setChecked(canvas().field_heat_map_visible());
  field_heat_map->setToolTip(attribute_tooltip(QStringLiteral("FieldHeatMap")));
  connect(field_heat_map, &QAction::toggled, this,
          [this](bool enabled) { canvas().set_field_heat_map_visible(enabled); });
  connect(guides, &QMenu::aboutToShow, this, [this, field_heat_map] {
    field_heat_map->setChecked(canvas().field_heat_map_visible());
  });
  {
    auto* flow_debug = view->addMenu(QStringLiteral("Video Flow Debug"));
    flow_debug->setObjectName(QStringLiteral("VideoFlowDebugMenu"));
    flow_debug->setToolTip(QStringLiteral("Inspect the optical flow of retimed video clips in the viewport only."));
    auto* group = new QActionGroup(flow_debug);
    const std::array<const char*, 4> names{"Off", "Flow Colors", "Vectors", "Occlusion"};
    for (std::size_t i = 0; i < names.size(); ++i) {
      auto* action = flow_debug->addAction(QString::fromLatin1(names[i]));
      action->setObjectName(QStringLiteral("VideoFlowDebug%1").arg(i));
      action->setCheckable(true); action->setChecked(canvas().video_flow_debug() == i); group->addAction(action);
      connect(action, &QAction::triggered, this, [this, i] { canvas().set_video_flow_debug(static_cast<std::uint8_t>(i)); });
    }
  }
  auto* helpers = guides->addAction(QStringLiteral("Helpers"));
  helpers->setObjectName(QStringLiteral("ShowHelpers"));
  helpers->setCheckable(true);
  helpers->setToolTip(attribute_tooltip(QStringLiteral("ShowHelpers")));
  canvas().set_helpers_visible(QSettings().value(QStringLiteral("view/showHelpers"), true).toBool());
  helpers->setChecked(canvas().helpers_visible());
  connect(helpers, &QAction::toggled, this, [this](bool visible) {
    QSettings().setValue(QStringLiteral("view/showHelpers"), visible);
    canvas().set_helpers_visible(visible);
  });
  auto* audio_waveforms = guides->addAction(QStringLiteral("Audio Waveforms"));
  audio_waveforms->setObjectName(QStringLiteral("ShowAudioWaveforms"));
  audio_waveforms->setCheckable(true);
  audio_waveforms->setToolTip(attribute_tooltip(QStringLiteral("audioFxWaveformsVisible")));
  canvas().set_audio_waveforms_visible(QSettings().value(QStringLiteral("view/showAudioWaveforms"), false).toBool());
  audio_waveforms->setChecked(canvas().audio_waveforms_visible());
  connect(audio_waveforms, &QAction::toggled, this, [this](bool visible) {
    QSettings().setValue(QStringLiteral("view/showAudioWaveforms"), visible);
    canvas().set_audio_waveforms_visible(visible);
  });
  auto* artboard_bounds = guides->addAction(QStringLiteral("Artboard Bounds"));
  artboard_bounds->setObjectName(QStringLiteral("ShowArtboardBounds"));
  artboard_bounds->setCheckable(true);
  artboard_bounds->setToolTip(attribute_tooltip(QStringLiteral("ShowArtboardBounds")));
  canvas().set_artboard_bounds_hidden(
      QSettings().value(QStringLiteral("view/hideArtboardBounds"), true).toBool());
  artboard_bounds->setChecked(!canvas().artboard_bounds_hidden());
  connect(artboard_bounds, &QAction::toggled, this, [this](bool visible) {
    QSettings().setValue(QStringLiteral("view/hideArtboardBounds"), !visible);
    canvas().set_artboard_bounds_hidden(!visible);
  });
  auto* layout_guides = guides->addAction(QStringLiteral("Layout Guides"));
  layout_guides->setObjectName(QStringLiteral("ShowLayoutGuides"));
  layout_guides->setCheckable(true);
  layout_guides->setChecked(workspace().snap_preferences.show_layout_guides);
  layout_guides->setToolTip(attribute_tooltip(QStringLiteral("ShowLayoutGuides")));
  panels_->snap.register_action("show-layout-guides", layout_guides);
  connect(layout_guides, &QAction::toggled, this, [this](bool enabled) {
    if (shell_.syncing()) return;
    workspace().snap_preferences.show_layout_guides = enabled;
    canvas().set_snap_preferences(workspace().snap_preferences);
    persist_layout();
    sync_panels();
  });
  auto* color_preview = view->addMenu(QStringLiteral("Color Preview"));
  color_preview->setObjectName(QStringLiteral("ColorPreviewMenu"));
  auto* preview_action = new QWidgetAction(color_preview);
  preview_action->setDefaultWidget(new ColorPreviewControl(canvas().preview_exposure(),
      [this](double stops) { (void)canvas().set_preview_exposure(stops); },
      {canvas().hdr_preference(), [this](auto preference) { (void)canvas().set_hdr_preference(preference); },
       [this] { return canvas().hdr_status(); },
       [this](std::optional<double> nits) { return canvas().set_hdr_peak_override(nits); }}, color_preview));
  color_preview->addAction(preview_action);
  color_preview->addSeparator();
  color_preview->setToolTipsVisible(true);
  (void)install_display_profile_menu(*color_preview, canvas(), [this](const DisplayProfileMonitor::State& state) {
    return canvas().set_display_transform(state.transform);
  });
  proof_preview_ = install_proof_preview_menu(*color_preview, window_, editor_,
      [this](const vecto::color::ProofPresentation& proof) { return canvas().set_proof(proof); }, [this] { sync_panels(); });

  view->addAction(panels_->tool_rail.text_tool()->fontManagerAction());
  auto* lottie_export=view->addAction(QStringLiteral("Lottie Export…"));
  lottie_export->setObjectName(QStringLiteral("LottieExport"));
  connect(lottie_export,&QAction::triggered,this,[this] {
    auto* window=static_cast<LottieExportWindow*>(window_.findChild<QDialog*>(QStringLiteral("LottieExportWindow")));
    if(!window)window=new LottieExportWindow(editor_,&window_,[this](vecto::core::Uuid id) {
      const auto finished=canvas().finish_text_edit_for_external_action();
      if(!finished.ok) { shell_.show_warning(QString::fromStdString(finished.message));return; }
      const auto selected=editor_.session.select(id,vecto::core::SelectionGesture::replace);
      if(!selected.ok) { shell_.show_warning(QString::fromStdString(selected.message));return; }
      canvas().submit_scene();sync_panels();
      if(const auto row=panels_->object_manager.tree()->rowIndex(QString::fromStdString(id.text()));row.isValid()) {
        for(auto parent=row.parent();parent.isValid();parent=parent.parent())panels_->object_manager.tree()->setExpanded(parent,true);
        panels_->object_manager.tree()->scrollTo(row,QAbstractItemView::PositionAtCenter);
      }
    },[this] {return canvas().transparency_background();});
    window->show();window->raise();window->activateWindow();
  });
  view->addSeparator();
  auto* panels = view->addMenu(QStringLiteral("Panels"));
  panels->setObjectName(QStringLiteral("WorkspacePanelsMenu"));
  panels->setToolTipsVisible(true);
  for (const auto* id : {"objects", "brushes", "explorer", "assets", "materials", "material_preview", "swatches", "references",
                         "attributes", "motion", "size_preview", "separations_preview"})
    if (auto* dock = panels_->docks.panel(QString::fromLatin1(id))) {
      auto* action = panels->addAction(dock->windowIcon(), dock->windowTitle());
      action->setObjectName(QStringLiteral("ShowPanel_%1").arg(QString::fromLatin1(id)));
      if (QString::fromLatin1(id) == "materials") action->setToolTip(attribute_tooltip("surface_material.panel"));
      if (QString::fromLatin1(id) == "size_preview") action->setToolTip(attribute_tooltip(QStringLiteral("SizePreview")));
      if (QString::fromLatin1(id) == "separations_preview")
        action->setToolTip(attribute_tooltip(QStringLiteral("SeparationsPreview")));
      if (QString::fromLatin1(id) == "material_preview") action->setToolTip(attribute_tooltip(QStringLiteral("MaterialPreview")));
      connect(action, &QAction::triggered, this, [this, dock] {
        if (!dock->isFloating() && panels_->docks.dockWidgetArea(dock) == Qt::RightDockWidgetArea)
          workspace().right_dock_collapsed = false;
        apply_layout();
        panels_->docks.activatePanel(dock->objectName());
        persist_layout();
      });
    }
  auto* right_dock = view->addAction(QStringLiteral("Toggle Right Dock"));
  right_dock->setObjectName(QStringLiteral("ToggleRightDockMenuAction"));
  connect(right_dock, &QAction::triggered, this, [this] {
    workspace().right_dock_collapsed = !workspace().right_dock_collapsed;
    apply_layout(); persist_layout();
  });
  auto* full_height = full_height_action_ = view->addAction(QStringLiteral("Full-height Right Panel"));
  full_height->setObjectName(QStringLiteral("FullHeightRightPanel"));
  full_height->setCheckable(true);
  full_height->setToolTip(attribute_tooltip(QStringLiteral("FullHeightRightPanel")));
  view->setToolTipsVisible(true);
  connect(full_height, &QAction::toggled, this, [this](bool enabled) {
    QSettings().setValue(QStringLiteral("view/fullHeightRightPanel"), enabled);
    apply_layout();
  });
  animation_mode_action_ = view->addAction(QStringLiteral("Animation Mode"));
  animation_mode_action_->setObjectName(QStringLiteral("AnimationModeMenuAction"));
  animation_mode_action_->setCheckable(true);
  animation_mode_action_->setChecked(workspace().animation_mode);
  connect(animation_mode_action_, &QAction::toggled, this, [this](bool enabled) {
    workspace().animation_mode = enabled;
    // An open Node Graph stays open: it does not belong to Animation Mode.
    if (!enabled && !panels_->timeline.transport()->nodeGraphActive()) workspace().timeline_expanded = false;
    apply_layout(); persist_layout();
  });
  auto* timeline = view->addAction(QStringLiteral("Expand Animation Timeline"));
  timeline->setObjectName(QStringLiteral("ToggleTimelineMenuAction"));
  connect(timeline, &QAction::triggered, this, [this] {
    workspace().animation_mode = true;
    workspace().timeline_expanded = !workspace().timeline_expanded;
    if (animation_mode_action_) animation_mode_action_->setChecked(true);
    apply_layout(); persist_layout();
  });
  auto* reset = view->addAction(QStringLiteral("Reset Workspace"));
  reset->setObjectName(QStringLiteral("ResetWorkspaceMenuAction"));
  connect(reset, &QAction::triggered, this, [this] {
    workspace() = vecto::application::default_workspace();
    panels_->docks.resetPanels();
    apply_layout(); persist_layout();
  });

  auto* tags_menu = create->addMenu(QStringLiteral("Tags"));
  vecto::ui::windows::add_material_tag_action(*tags_menu,editor_,[this]{canvas().submit_scene();sync_panels();},[this](QString message){shell_.show_warning(message);});
  auto* add_graph = tags_menu->addAction(QStringLiteral("Node Graph"));
  add_graph->setObjectName(QStringLiteral("AddNodeGraphMenuAction"));
  add_graph->setToolTip(QStringLiteral("Attach a property node graph to each selected object"));
  connect(add_graph, &QAction::triggered, this, [this] {
    const auto finished = canvas().finish_text_edit_for_external_action();
    if (!finished.ok) { shell_.show_warning(QString::fromStdString(finished.message)); return; }
    const auto result = editor_.node_graphs.add_node_graphs();
    if (result.ok && editor_.session.selection().primary) {
      const auto owner = *editor_.session.selection().primary;
      if (const auto* object = editor_.session.document().object_of(owner); object && !object->node_graphs.empty()) {
        workspace().timeline_expanded = true;
        panels_->timeline.transport()->setNodeGraph({owner, object->node_graphs.back().id});
      }
    }
    canvas().submit_scene(); sync_panels(); show_status(QString::fromStdString(result.message));
  });
  // Constraint tags follow a picked target object (docs/features/constraints.md).
  auto* constraints_menu = tags_menu->addMenu(QStringLiteral("Constraints"));
  constraints_menu->setObjectName(QStringLiteral("ConstraintsMenu"));
  constraints_menu_ = constraints_menu;
  canvas().set_constraints_menu(constraints_menu);
  using vecto::core::ObjectConstraintKind;
  for (const auto kind : {ObjectConstraintKind::transform, ObjectConstraintKind::parent, ObjectConstraintKind::aim,
                          ObjectConstraintKind::limit, ObjectConstraintKind::distance, ObjectConstraintKind::path_follow,
                          ObjectConstraintKind::attach, ObjectConstraintKind::track, ObjectConstraintKind::stabilize,
                          ObjectConstraintKind::landmark,
                          ObjectConstraintKind::spring, ObjectConstraintKind::delay, ObjectConstraintKind::spring_chain}) {
    if (kind == ObjectConstraintKind::aim || kind == ObjectConstraintKind::path_follow ||
        kind == ObjectConstraintKind::spring)
      constraints_menu->addSeparator();
    const auto label = QString::fromUtf8(vecto::core::object_constraint_kind_label(kind).data());
    auto* action = constraints_menu->addAction(ui_icon(constraint_kind_icon(kind), {18, 18}), label);
    action->setObjectName(QStringLiteral("Add%1ConstraintMenuAction").arg(QString(label).remove(QLatin1Char(' '))));
    action->setToolTip(constraint_kind_tooltip(kind));
    connect(action, &QAction::triggered, this, [this, kind] {
      const auto finished = canvas().finish_text_edit_for_external_action();
      if (!finished.ok) { shell_.show_warning(QString::fromStdString(finished.message)); return; }
      const auto result = editor_.constraints.add_tags(kind);
      canvas().submit_scene(); sync_panels();
      show_status(QString::fromStdString(
          !result.ok ? result.message
          : vecto::core::constraint_kind_has_targets(kind) ? std::string("Pick the target with the sampler or drop an object on it")
                                                           : std::string("Adjust the constraint in Attributes")));
    });
  }
  constraints_menu->addSeparator();
  // An IK Chain tag joins a root Bone to an end Bone below it; it shares Objects › Rig › Add IK.
  auto* ik_chain = constraints_menu->addAction(ui_icon(u"bone", {18, 18}), QStringLiteral("IK Chain"));
  ik_chain->setObjectName(QStringLiteral("AddIkChainConstraintMenuAction"));
  ik_chain->setToolTip(QStringLiteral("Add an IK Chain tag from the selected root Bone to an end Bone below it"));
  connect(ik_chain, &QAction::triggered, this, [this] { if (commands_.add_ik_chain) commands_.add_ik_chain(); });
  // A Poses tag on a rig root blends captured poses (rigging Stage 10c).
  auto* poses = constraints_menu->addAction(ui_icon(constraint_kind_icon(ObjectConstraintKind::poses), {18, 18}),
                                            QStringLiteral("Poses"));
  poses->setObjectName(QStringLiteral("AddPosesTagMenuAction"));
  poses->setToolTip(constraint_kind_tooltip(ObjectConstraintKind::poses));
  connect(poses, &QAction::triggered, this, [this] {
    const auto finished = canvas().finish_text_edit_for_external_action();
    if (!finished.ok) { shell_.show_warning(QString::fromStdString(finished.message)); return; }
    const auto result = editor_.constraints.add_tags(ObjectConstraintKind::poses);
    canvas().submit_scene(); sync_panels();
    show_status(QString::fromStdString(result.ok ? std::string("Pose the rig, then Capture Pose in Attributes") : result.message));
  });
  constraints_menu->addSeparator();
  auto* bake = constraints_menu->addAction(QStringLiteral("Bake Transforms…"));
  bake->setObjectName(QStringLiteral("BakeConstraintsMenuAction"));
  bake->setToolTip(QStringLiteral("Bake the constrained pose of the selected constraints (or all) to Direct keys, then disable them"));
  connect(bake, &QAction::triggered, this, [this] { if (commands_.bake_constraints) commands_.bake_constraints(); });
#ifdef VECTO_HAS_PHYSICS
  physics_menu_ = new PhysicsMenu(editor_, {
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString message) { show_status(std::move(message)); },
      [this] { panels_->attributes.tabs()->setCurrentWidget(panels_->attributes.physics_attributes_scroll()); },
      [] { return current_creation_mode(); },
      [this] { return canvas().collision_shapes_visible(); },
      [this](bool visible) { canvas().set_collision_shapes_visible(visible); }}, &window_);
  create->insertMenu(fx->menuAction(), physics_menu_);
    canvas().set_physics_menu(physics_menu_);
#endif
  canvas().set_creation_menu(create);
  auto* help = panels_->header.menu_bar()->addMenu(QStringLiteral("Help"));
  help->setObjectName(QStringLiteral("HelpMenu"));
  help->setToolTipsVisible(true);
  auto* manual = help->addAction(QStringLiteral("Vecto Help"));
  manual->setObjectName(QStringLiteral("VectoHelpMenuAction"));
  connect(manual, &QAction::triggered, this, [this] { open_help_page(&window_, help_home_url()); });
  auto* sdk = help->addAction(QStringLiteral("Vecto SDK"));
  sdk->setObjectName(QStringLiteral("VectoSdkMenuAction"));
  sdk->setToolTip(attribute_tooltip(QStringLiteral("VectoSdkMenuAction")));
  connect(sdk, &QAction::triggered, this, [this] {
    open_help_page(&window_, help_home_url().resolved(QUrl(QStringLiteral("sdk/index.html"))));
  });
  help->addSeparator();
  struct WebLink {
    const char* label;
    const char* name;
    const char* url;
  };
  static constexpr WebLink web_links[]{
      {"Tutorials", "VectoTutorialsMenuAction", "https://aydinyanik.github.io/vecto-website/tutorials.html"},
      {"Vecto Website", "VectoWebsiteMenuAction", "https://aydinyanik.github.io/vecto-website/"},
      {"Vecto on GitHub", "VectoGitHubMenuAction", "https://github.com/aydinyanik/vecto"},
      {"Donate", "VectoDonateMenuAction", "https://www.paypal.com/donate/?hosted_button_id=BBHM3AD4HWZ5N"},
  };
  for (const auto& link : web_links) {
    auto* action = help->addAction(QString::fromLatin1(link.label));
    action->setObjectName(QString::fromLatin1(link.name));
    action->setToolTip(attribute_tooltip(action->objectName()));
    connect(action, &QAction::triggered, this, [this, url = QUrl(QString::fromLatin1(link.url))] {
      if (!QDesktopServices::openUrl(url))
        show_status(QStringLiteral("Could not open your browser. Visit ") + url.toString());
    });
  }
  help->addSeparator();
  auto* about = help->addAction(QStringLiteral("About Vecto"));
  about->setObjectName(QStringLiteral("AboutVectoMenuAction"));
  connect(about, &QAction::triggered, this, [this] { show_about_dialog(&window_); });
}

}  // namespace vecto_desktop
