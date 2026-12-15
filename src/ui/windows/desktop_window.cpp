#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "setup_package_navigation.hpp"
#include "timeline_editor_docks.hpp"
#include "timeline_drawing_lane.hpp"
#include "character_template_controls.hpp"
#include "desktop_window.hpp"
#include <QtGui/QScreen>
#include "lens_designer_panel.hpp"
#include "fx_stage_preview.hpp"
#include "../desktop/color_mixer_bar.hpp"
#include "../desktop/automation_server.hpp"
#include "automation_settings_page.hpp"
#include "../desktop/document_backup_service.hpp"
#include "brush_shelf.hpp"
#include "tracking_controller.hpp"
#include "splat_mesh_controller.hpp"
#include "in_app_drag.hpp"
#include "blob_knife_tool_flyout.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/effect_family.hpp"
#include "hotkey_preferences.hpp"
#include "hotkey_context_menu.hpp"
#include "animation_field_surface.hpp"
#include "../field_menu_command.hpp"
#include "../tablet_input.hpp"
#include "drawing_thumbnails.hpp"
#include "constraint_tag_controls.hpp"
#include "idle_prebuilder.hpp"
#include "effect_menu_preview.hpp"
#include "branch_rasterizer.hpp"
#include "../../renderer/skia_drawing_thumbnail.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/application/setup_package.hpp"
#include <QtCore/QFileInfo>
#include <QtWidgets/QAbstractButton>
#include <QtCore/QHash>
#include "size_preview_panel.hpp"
#include "separations_preview_panel.hpp"
#include "material_preview_panel.hpp"

namespace vecto_desktop {

VectoWindow::VectoWindow(bool smoke, StartupProgress progress)
    : VectoWindow(Startup{.smoke = smoke, .document = vecto::core::Document::make_new(),
                         .progress = std::move(progress)}) {
#ifdef _WIN32
  // The initial 1920 x 1080 size is in logical pixels. On a scaled display
  // even the window buttons can end up outside the work area before first show.
  if (smoke || isMaximized() || isFullScreen() || !screen()) return;
  const QRect available = screen()->availableGeometry();
  if (!available.isValid() || size().boundedTo(available.size()) == size()) return;

  // Give Restore a reachable normal window and let Qt perform the maximize.
  QRect normal(QPoint(), size().boundedTo(available.size() * 0.9).expandedTo(minimumSize()));
  normal.moveCenter(available.center());
  setGeometry(normal);
  setWindowState(Qt::WindowMaximized);
#endif
}

VectoWindow::VectoWindow(Startup startup)
    : editor_(std::move(startup.document)), smoke_(startup.smoke) {
  setObjectName(QStringLiteral("vectoProductShell"));
  setWindowTitle(QStringLiteral("Vecto — Untitled"));
  setMinimumSize(500, 420);
  resize(startup.size);
  install_hotkey_command_surface(this, [this] { return canvas_ && !typing_context() && !ime_composing_; });
  new TrackingController(editor_, [this] { sync_panel_values(); }, [this](const std::vector<vecto::core::Uuid>& trackers) {
    if (!object_manager_) return;
    auto& model = object_manager_->tree()->hierarchyModel();
    for (const auto& tracker : trackers) model.refresh(model.rowIndex(tracker));
  }, this);
  new SplatMeshController(editor_, [this] { sync_panel_values(); }, this);
  create_widgets(startup.progress); install_scrollbar_hover_cursors(*this);
  qApp->installEventFilter(this);
  vecto::ui::TabletInput::install_for_wayland();
  vecto::ui::TabletInput::install_for_windows();
  InAppDrag::install_for_wayland();
#ifdef VECTO_LINKED_IMAGES
  setAcceptDrops(true);
#endif
  if (startup.progress) startup.progress(QStringLiteral("Restoring workspace layout..."));
  restore_layout();
  if (startup.sync) sync_panels();
  // Settings › Python & MCP opens or closes the endpoint live.
  const auto sync_automation = [this] {
    if (!vecto::ui::windows::automation_preferences().enabled()) { automation_.reset(); return; }
    if (automation_) return;
    try { automation_ = std::make_unique<AutomationServer>(*this, *this); }
    catch (const std::exception& error) { show_warning(QString::fromUtf8(error.what())); }
  };
  sync_automation();
  connect(&vecto::ui::windows::automation_preferences(), &vecto::ui::windows::AutomationPreferences::changed, this,
          sync_automation);
}

VectoWindow::~VectoWindow() = default;

void VectoWindow::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  apply_layout();
}

void VectoWindow::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_F6) {
    event->ignore();
    return;
  }
  QWidget::keyPressEvent(event);
}

void VectoWindow::inputMethodEvent(QInputMethodEvent* event) {
  ime_composing_ = !event->preeditString().isEmpty();
  QWidget::inputMethodEvent(event);
}

void VectoWindow::closeEvent(QCloseEvent* event) {
  if (smoke_) {
    event->accept();
    return;
  }
  // Ask about open Brush Settings while this window is still shown. Left to Qt, the
  // prompt appears after the window is hidden and cancels the quit, leaving a
  // windowless process behind.
  if (brush_panel_ && !brush_panel_->closeSettings()) {
    event->ignore();
    return;
  }
  if (projects_ && !projects_->confirm_close_all()) {
    event->ignore();
    return;
  }
  persist_layout();
  event->accept();
}

void VectoWindow::create_widgets(const StartupProgress& progress) {
  if (progress) progress(QStringLiteral("Loading commands and menus..."));
  header_ = new HeaderBar(*this, {.request_new = [this] { request_new(); },
                                  .open = [this] { open_document(); },
                                  .save = [this] { save_document(); },
                                  .undo = [this] { navigate_history(false); },
                                  .redo = [this] { navigate_history(true); }});
  creation_actions_ = new CreationActions(*this, *this, {
      .import_alembic = [this](vecto::core::CreationMode mode) {
#ifdef VECTO_ALEMBIC
        attributes_panel_->alembic_controls()->place(mode);
#else
        (void)mode;
#endif
      },
      .effect_target = [this] { return object_manager_->tree()->effectAddTarget(); },
      .inspect_added_effect = [this] { inspect_added_effect(); },
      .effect_selection = [this] {
        std::vector<vecto::core::EffectSelection> result;
        for (const auto& row : object_manager_->tree()->selectedRowsInOrder())
          if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("appearance-effect"))
            result.push_back({vecto::core::Uuid{row.data(Qt::UserRole + 2).toString().toStdString()},
                              vecto::core::Uuid{row.data(Qt::UserRole).toString().toStdString()}});
        return result;
      }});
  set_branch_rasterizer(make_branch_rasterizer());
  command_palette_ = new CommandPalette(*this, *this);
  application_menus_ = new ApplicationMenus(*this, *this, {
      .request_new = [this] { request_new(); },
      .open = [this] { open_document(); },
      .paste = [this] { paste_clipboard(); },
      .delete_selection = [this] { delete_selected_objects(); },
      .save = [this](bool save_as) { save_document(save_as); },
      .navigate_history = [this](bool redo) { navigate_history(redo); },
      .populate_recent_documents = [this](QMenu& menu) { populate_recent_documents(menu); },
      .typing = [this] { return typing_context() || ime_composing_; },
      .add_ik_chain = [this] { if (auto* action = creation_actions_->add_rig_chain_action()) action->trigger(); },
      .bake_constraints = [this] { if (auto* action = creation_actions_->bake_rig_action()) action->trigger(); },
      .place = [this]([[maybe_unused]] const QStringList& paths, [[maybe_unused]] vecto::core::CreationMode mode) {
#ifdef VECTO_LINKED_IMAGES
        place_media(paths, mode);
#endif
      }});
  if (progress) progress(QStringLiteral("Loading toolbars and fonts..."));
  // Large panels are built inside their docks, and the canvas and its context
  // bar inside the dock area's viewport: moving a finished tree restyles all of it.
  workspace_docks_ = new WorkspaceDocks(this);
  workspace_docks_->lower();
  context_ = new ContextToolbar(*this, workspace_docks_->centralWidget());
  shape_builder_context_ = new ShapeBuilderBar(*this, context_);
  context_->create_text_bar();
  quick_fields_ = new AppearanceQuickFields(*this, *this, *context_, {
      .open_appearance_settings = [this](QWidget& anchor, vecto::core::AppearanceEntryKind kind) {
        if (appearance_settings_popover_) appearance_settings_popover_->showBelow(anchor, kind);
      },
      .set_stroke_target = [this](bool stroke) { swatch_stroke_target_ = stroke; }});
  rig_setup_button_ = new RigSetupButton(*this, *context_);
  dock_chrome_ = new DockChrome(*this, *this, *context_, [this] { workspace_docks_->resetPanels(); });
    tool_rail_ = new ToolRail(*this, creation_actions_->create_rectangle_action(),
        creation_actions_->create_background_action(), creation_actions_->primitive_actions(),
        [this] { show_font_manager(); }, this);
    canvas_ = new ProductCanvas(editor_, [this] {
          const bool selection_changed = shell_changes_.peek(editor_).selection;
          sync_panels({.viewport_selection = true});
          if (selection_changed && object_manager_) object_manager_->follow_viewport_selection();
        },
        [this](QString error) { show_warning(error); },  // a refused or failed edit: an ordinary notice
        [this](QString message) {
          if (status_bar_) status_bar_->show_canvas_message(message);
        },
        [this] { workspace_.active_panel = vecto::application::Panel::attributes; }, workspace_docks_->centralWidget());
    canvas_->renderer_stopped = [this](QString error) { renderer_error(error); };
    canvas_->value_previewed = [this] { sync_panel_values(); };
    canvas_->shape_builder_previewed = [this] { shape_builder_context_->refresh(); };
    canvas_->set_snap_preferences(workspace_.snap_preferences);
    if (progress) progress(QStringLiteral("Loading drawing tools..."));
    pencil_context_ = new PencilBar(*this, context_);
    pencil_cleanup_context_ = new PencilCleanupBar(*this, canvas_);
    pen_point_context_ = new PenPointBar(*this, canvas_);
    // Not under canvas_: children of the WA_PaintOnScreen canvas are native, and
    // setTweenBar() moves this bar into the timeline, which then made the whole
    // timeline ancestry native (a full-window copy per native window every frame).
    tween_context_ = new TweenBar(*this, this);
    // Picking a rail tool closes the Tween bar.
    for (auto* tool : tool_rail_->findChildren<QAbstractButton*>(QString(), Qt::FindDirectChildrenOnly))
      connect(tool, &QAbstractButton::clicked, this, [this] { editor_.drawing_layers.close_tween_bar(); sync_panels(); });
    mask_quick_context_ = new MaskQuickBar(editor_, [this] { canvas_->submit_scene(); sync_panels(); },
        [this] { canvas_->submit_scene(); sync_panel_values(); }, [this](QString message) { show_status(message); }, canvas_);
    field_quick_context_ = new FieldQuickBar(editor_, [this] { canvas_->submit_scene(); sync_panels(); },
        [this] { canvas_->submit_scene(); sync_panel_values(); }, [this](QString message) { show_status(message); },
        [this] {
          workspace_docks_->activatePanel(QStringLiteral("attributes"));
          attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->field_remap_controls());
        }, context_);
    splat_mesh_context_ = new SplatMeshActions(editor_, [this](QString message) { show_warning(message); },
        [this] { sync_panels(); }, context_);
    splat_mesh_context_->hide();
    color_mixer_ = new ColorMixerBar(*this, context_);
    point_cloud_context_ = new PointCloudBar(*this, canvas_);
    canvas_->point_cloud_brush_changed = [this] {
      const bool mode_changed = point_cloud_context_->refresh();
      if (attributes_panel_->point_cloud_attributes()) attributes_panel_->point_cloud_attributes()->refresh_brush();
      if (mode_changed) apply_layout();
    };
    for (auto ensure : {&VectoWindow::ensure_paint_field_context, &VectoWindow::ensure_fill_context,
                        &VectoWindow::ensure_pixel_selection_context})
      vecto::ui::windows::IdlePrebuilder::shared().enqueue(this, [this, ensure] { (this->*ensure)(); });
    paint_field_brush_changed() = [this] {
      canvas_->sync_liquify_snapshot_question();
      refresh_paint_field_context();
      // The Fill bar shows the same paint color.
      refresh_fill_context();
      sync_panel_values();
      canvas_->submit_scene();
    };
    artistic_text_context_ = new ArtisticTextBar(*this, canvas_);
    gradient_context_ = new GradientContextBar(*this,
        [this](QPushButton& anchor, vecto::core::AppearanceEntryKind kind) {
          if (appearance_settings_popover_) appearance_settings_popover_->showBelow(anchor, kind);
        }, canvas_);
    snap_control_ = new SnapControl(*this, header_->frame());
    alignment_control_ = new AlignmentControl(*this, header_->frame());
    transform_control_ = new TransformControl(*this, header_->frame());
#include "desktop_canvas_context_setup.inc"
#ifdef VECTO_LINKED_IMAGES
  frame_image_export_ = std::make_unique<FrameImageExport>(editor_, this,
      [this](QString message) { show_status(message); }, [this](QString error) { show_warning(error); });
  canvas_->save_frame_image = [this](const vecto::core::Uuid& board) {
    const auto finished = canvas_->finish_text_edit_for_external_action();
    if (!finished.ok) { show_status(QString::fromStdString(finished.message)); return; }
    frame_image_export_->save(board, document_path_);
  };
#endif
  context_->create_actions(*alignment_control_, *transform_control_, *snap_control_);
  if (progress) progress(QStringLiteral("Loading object hierarchy..."));
  dock_chrome_->create_right_dock();
  object_manager_ = new ObjectManagerPanel(*this, workspace_docks_->panelDock(QStringLiteral("objects")));
  // Artboard rows selected in the Object Manager can be dragged around the artboard grid.
  // The tree is created later (ObjectManagerPanel::create_tree), which also refreshes the
  // canvas outlines when its row selection changes.
  canvas_->selected_artboards = [this] {
    const auto* tree = object_manager_->tree();
    return tree ? tree->selectedArtboards() : std::vector<vecto::core::Uuid>{};
  };
  attributes_panel_ = new AttributesPanel(*this, workspace_docks_->panelDock(QStringLiteral("attributes")), {
      .refresh_transport = [this] { timeline_->transport()->refresh(); },
      .add_rig_chain = [this] { if (creation_actions_->add_rig_chain_action()) creation_actions_->add_rig_chain_action()->trigger(); },
      .focused_style = [this] { return object_manager_->tree()->focusedStyle(); },
      .activate_dock = [this](const QString& panel) { workspace_docks_->activatePanel(panel); },
      .set_dock_tool_tip = [this](const QString& tip) {
        workspace_docks_->setPanelToolTip(QStringLiteral("attributes"), tip);
      },
      .reset_coordinates = [this] { alignment_control_->reset_coordinates_button()->click(); }});
  if (progress) progress(QStringLiteral("Loading brushes..."));
#include "desktop_brush_setup.inc"
  brush_shelf_ = new BrushShelf(*brush_panel_, [this] {
    workspace_docks_->activatePanel(QStringLiteral("brushes"));
  }, context_);
  if (progress) progress(QStringLiteral("Loading swatches and colors..."));
#include "desktop_swatch_setup.inc"
  object_manager_->create_tree();
  object_manager_->tree()->swatchStrokeActive = [this] { return swatch_stroke_target_; };
  object_manager_->tree()->customControlsActivated = [this](vecto::core::Uuid owner) {
    const auto finished = canvas_->finish_text_edit_for_external_action();
    if (!finished.ok) { show_warning(QString::fromStdString(finished.message)); return; }
    const auto selected = editor_.session.set_selection(owner);
    if (!selected.ok) { show_warning(QString::fromStdString(selected.message)); return; }
    workspace_.active_panel = vecto::application::Panel::attributes;
    canvas_->submit_scene();
    sync_panels();
    attributes_panel_->open_custom_controls();
  };
  object_manager_->tree()->physicsTagActivated = [this](vecto::core::Uuid owner) {
    const auto finished = canvas_->finish_text_edit_for_external_action();
    if (!finished.ok) { show_warning(QString::fromStdString(finished.message)); return; }
    const auto selected = std::ranges::find(editor_.session.selection().ordered, owner) !=
            editor_.session.selection().ordered.end()
        ? editor_.session.set_selection(editor_.session.selection().ordered, owner)
        : editor_.session.set_selection(owner);
    if (!selected.ok) { show_warning(QString::fromStdString(selected.message)); return; }
    workspace_.active_panel = vecto::application::Panel::attributes;
    canvas_->submit_scene();
    sync_panels();
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->physics_attributes_scroll());
  };
  object_manager_->tree()->setObjectName(QStringLiteral("objectManagerRows"));
  canvas_->fx_stage_preview = new FxStagePreview(*canvas_, *object_manager_->tree(), editor_);
  object_manager_->tree()->graphTagActivated = [this](vecto::core::NodeGraphRef ref, bool open) {
    const auto finished = canvas_->finish_text_edit_for_external_action();
    if (!finished.ok) { show_warning(QString::fromStdString(finished.message)); return; }
    const auto selected = editor_.session.set_selection(ref.owner);
    if (!selected.ok) { show_warning(QString::fromStdString(selected.message)); return; }
    // A linked instance has no nodes of its own; edit its shared source.
    if (const auto* tag = vecto::core::node_graph(editor_.session.document(), ref); tag && !tag->instance_tag.empty())
      ref = {tag->instance_owner, tag->instance_tag};
    if (open) workspace_.timeline_expanded = true;
    timeline_->transport()->setNodeGraph(ref, open); canvas_->submit_scene(); sync_panels();
  };
  node_graph_navigation() = [window = QPointer<VectoWindow>(this)](vecto::core::NodeGraphRef ref, std::optional<vecto::core::Uuid> node) {
    if (!window) return;
    window->workspace_.timeline_expanded = true;
    window->timeline_->transport()->setNodeGraph(ref, true);
    if (node) window->timeline_->transport()->graphEditor()->revealNode(*node);
    window->canvas_->submit_scene(); window->sync_panels();
  };
  node_graph_show() = [window = QPointer<VectoWindow>(this)](vecto::core::NodeGraphRef ref) {
    if (!window || !window->timeline_->transport()->graphEditor()->isVisible()) return;
    window->timeline_->transport()->setNodeGraph(ref, false);
  };
  node_graph_selection() = [window = QPointer<VectoWindow>(this)](vecto::core::NodeGraphRef ref, vecto::core::Uuid node) {
    if (window) window->timeline_->transport()->graphEditor()->selectNodeIn(ref, node);
  };
  object_manager_->tree()->setAccessibleName(QStringLiteral("Object Manager hierarchy"));
  object_manager_->create_compositing();
  object_manager_->create_lock();
#include "desktop_manager_setup.inc"
  attributes_panel_->create_artboard_controls();
  artboard_menu_ = std::make_unique<ArtboardContextMenu>(
      editor_, [this] { canvas_->submit_scene(); sync_panels(); },
      [this](QString error) { show_warning(error); }, object_manager_->tree());
  connect(object_manager_->tree(), &QWidget::customContextMenuRequested, this, [this](QPoint point) {
    if (object_manager_->tree()->showAudioFxContextMenu(point)) return;
    if (object_manager_->tree()->showTagContextMenu(point)) return;
    if (const auto thumbnail = object_manager_->tree()->thumbnailAt(point);
        thumbnail && show_thumbnail_selection_menu(*thumbnail, object_manager_->tree()->viewport()->mapToGlobal(point))) return;
    const auto item = object_manager_->tree()->indexAt(point);
    if (!item.isValid()) return;
    // Finishing a text edit syncs the hierarchy rows. Copy every value needed
    // from the row before that operation.
    const auto row_kind = item.data(Qt::UserRole + 1).toString();
    const auto row_id = item.data(Qt::UserRole).toString();
    const QPoint global = object_manager_->tree()->viewport()->mapToGlobal(point);
    const auto finished = canvas_->finish_text_edit_for_external_action();
    if (!finished.ok) {
      show_status(QString::fromStdString(finished.message));
      return;
    }
    if (row_kind == QStringLiteral("artboard")) {
      artboard_menu_->show(vecto::core::Uuid{row_id.toStdString()}, global);
      return;
    }
    if (row_kind == QStringLiteral("style-tag") ||
        row_kind.startsWith(QStringLiteral("appearance-"))) {
      attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->appearance_attributes());
      return;
    }
    object_manager_->tree()->focusTag({}, HierarchyTagFocus::none);
    (void)editor_.point_tags.select_point_selection_tag(std::nullopt);
    (void)editor_.session.select_effect(std::nullopt);
    const vecto::core::Uuid id{row_id.toStdString()};
    if (std::ranges::find(editor_.session.selection().ordered, id) == editor_.session.selection().ordered.end())
      (void)editor_.session.select(id, vecto::core::SelectionGesture::replace);
    // Publish the context target before an action can reselect a child. Otherwise
    // the change cursor can miss tracker -> video -> tracker while Qt keeps video selected.
    sync_panels();
    const bool convertible = std::ranges::any_of(editor_.session.selection().ordered, [&](const auto& selected) {
      return editor_.session.document().find_primitive(selected);
    });
    QMenu menu(object_manager_->tree());
    add_object_node_fx_menu(menu, editor_, [this] { canvas_->submit_scene(); sync_panels(); },
        [this](QString error) { show_warning(std::move(error)); });
    populate_default_object_menu(menu, editor_,
        [this] { canvas_->submit_scene(); sync_panels(); },
        [this](QString error) { show_warning(std::move(error)); }, application_menus_->physics_menu(),
        [this](const auto& id) { canvas_->frame_item(id); }, canvas_->paste_image_from_clipboard,
        application_menus_->constraints_menu());
    if (convertible)
      add_convert_to_curves(menu, QStringLiteral("ConvertToCurvesObjectManagerAction"),
                            [this] { canvas_->convert_selection_to_curves(); });
#ifdef VECTO_LINKED_IMAGES
    if (assets_panel_) {
      menu.addSeparator();
      auto* asset_menu = menu.addMenu(QStringLiteral("Asset"));
      asset_menu->setToolTipsVisible(true);
      auto* save = asset_menu->addAction(QStringLiteral("Save Selection to Library…"));
      save->setObjectName(QStringLiteral("SaveSelectionToLibraryAction"));
      connect(save, &QAction::triggered, assets_panel_, &AssetsPanel::save_selection);
      if (const auto owner = editor_.session.selection().primary; owner && editor_.session.selection().ordered.size() == 1) {
        if (const auto placement = vecto::application::setup_package(editor_.session.document(), *owner)) {
          add_setup_package_actions(*asset_menu,
              [this, owner = *owner] { object_manager_->edit_package_contents(owner); },
              [this] { attributes_panel_->edit_asset_interface(); },
              [this, owner = *owner, placement = *placement] {
            vecto::ui::run_field_menu_command(object_manager_, this, [this, owner, placement] {
              const auto result = editor_.properties.unpack_preset(owner, placement);
              if (!result.ok) show_warning(QString::fromStdString(result.message));
              canvas_->submit_scene(); sync_panels();
            });
          });
        }
      }
    }
#endif
    menu.exec(global);
  });
  creation_bar_ = new CreationBar(object_manager_);
  auto* object_menu = new QMenu(creation_bar_->categories()[0]);
  creation_actions_->populate_objects_menu(*object_menu);
  creation_bar_->categories()[0]->setPopupMenu(object_menu);
  auto* modifier_menu = new QMenu(creation_bar_->categories()[1]);
  creation_actions_->populate_modifiers_menu(*modifier_menu);
  creation_bar_->categories()[1]->setPopupMenu(modifier_menu);
  auto* generator_menu = new QMenu(creation_bar_->categories()[2]);
  creation_actions_->populate_generators_menu(*generator_menu);
  creation_bar_->categories()[2]->setPopupMenu(generator_menu);
  auto* effector_menu = new QMenu(creation_bar_->categories()[3]);
  for (auto* action : creation_actions_->effector_actions()) effector_menu->addAction(action);
  creation_bar_->categories()[3]->setPopupMenu(effector_menu);
  auto* field_menu = new QMenu(creation_bar_->categories()[4]);
  creation_actions_->populate_fields_menu(*field_menu);
  creation_bar_->categories()[4]->setPopupMenu(field_menu);
#include "desktop_fx_toolbar_setup.inc"
  attributes_panel_->create_pages(progress);
  if (progress) progress(QStringLiteral("Loading appearance popover..."));
#include "desktop_appearance_setup.inc"
  if (progress) progress(QStringLiteral("Loading timeline..."));
#include "desktop_footer_setup.inc"
  // A Storyboard picture selects its artboard in the Object Manager, opens and frames it.
  timeline_->transport()->revealArtboard = [this](const vecto::core::Uuid& id) {
    auto* tree = object_manager_->tree();
    const auto row = tree ? tree->rowIndex(QString::fromStdString(id.text())) : QModelIndex{};
    if (row.isValid()) {
      tree->selectionModel()->setCurrentIndex(row, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      tree->scrollTo(row);
      activate_manager_item(row);
    } else if (const auto result = editor_.artboards.activate_artboard(id); !result.ok) {
      show_warning(QString::fromStdString(result.message));
    }
    canvas_->frame_item(id);
  };
  timeline_->transport()->setTweenBar(tween_context_);
  new TimelineEditorDocks(*timeline_->transport(), *workspace_docks_, [this] {
    if (!smoke_) persist_layout();
  });
  projects_ = new ProjectController(*this, editor_, *canvas_, *header_->project_tabs(),
      document_path_, [this] { return save_document(); }, [this] {
        if (file_explorer_) file_explorer_->document_changed();
#ifdef VECTO_LINKED_IMAGES
        attributes_panel_->image_controls()->reload_sources();
#endif
        sync_panels();
      });
  new DocumentBackupService(*this, editor_, *projects_, [this](const QString& file) {
        open_document(file, true);
        show_status(QStringLiteral("Opened backup \"%1\" as a new unsaved project").arg(QFileInfo(file).fileName()));
      }, [this](const QString& message) { show_warning(message); }, [this] { return smoke_; });
}

}  // namespace vecto_desktop

#ifndef _WIN32
namespace vecto_desktop {

void VectoWindow::begin_linux_validation(bool smoke, QString ready_file, QString capture_file,
                                         std::function<bool()> smoke_check) {
  if (smoke) {
    const auto created = editor_.creation.create_rectangle();
    if (!created.ok || !editor_.session.selection().primary) {
      std::fprintf(stderr, "Linux desktop smoke: rectangle creation failed\n");
      QApplication::exit(1); return;
    }
    sync_panels(); canvas_->submit_scene();
  }
  auto* timer = new QTimer(this);
  timer->setInterval(100);
  auto elapsed = std::make_shared<QElapsedTimer>(); elapsed->start();
  connect(timer, &QTimer::timeout, this,
      [this, timer, elapsed, smoke, ready_file, capture_file, smoke_check = std::move(smoke_check)] {
    const auto metrics = canvas_->metrics();
    const bool ready = isVisible() && windowHandle() && windowHandle()->isExposed() &&
        canvas_->renderer_healthy() && metrics.frames_presented > 0 &&
        (!smoke || !editor_.frame.scene().items.empty());
    if (!ready || elapsed->elapsed() < 500) {
      if (elapsed->elapsed() < 15000) return;
      timer->stop(); timer->deleteLater();
      std::fprintf(stderr, "Linux desktop validation: no healthy presented frame within 15 seconds\n");
      QApplication::exit(1); return;
    }
    timer->stop(); timer->deleteLater();
    bool success = !smoke_check || smoke_check();
    if (!capture_file.isEmpty()) {
      const auto image = screen()->grabWindow(winId());
      success = !image.isNull() && image.save(capture_file);
      if (!success) std::fprintf(stderr, "Linux desktop validation: native window capture failed\n");
    }
    if (success && !ready_file.isEmpty()) {
      QSaveFile output(ready_file);
      const auto payload = QByteArray::number(QCoreApplication::applicationPid()) + '\n';
      success = output.open(QIODevice::WriteOnly) && output.write(payload) == payload.size() && output.commit();
      if (!success) std::fprintf(stderr, "Linux desktop validation: readiness file write failed\n");
    }
    if (success) std::fprintf(stdout, "Vecto Linux desktop ready: %llu presented frames\n",
        static_cast<unsigned long long>(metrics.frames_presented));
    if (smoke || !success) QApplication::exit(success ? 0 : 1);
  });
  timer->start();
}

}  // namespace vecto_desktop
#endif
