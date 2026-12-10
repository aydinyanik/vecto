    vecto::ui::windows::DrawingThumbnails::set_rasterizer(&vecto::renderer::render_artboard_thumbnail);
    timeline_ = new TimelineDock(*this, [this] { timeline_edited(); }, this);
    // An FX Graph node's Viewer gesture previews its result on the canvas.
    timeline_->transport()->graphEditor()->fxStagePreviewRequested = [this](const vecto::core::FxBranchSource& source) {
      if (canvas_->fx_stage_preview) canvas_->fx_stage_preview->preview(source);
    };
    if (progress) progress(QStringLiteral("Loading motion presets..."));
    motion_panel_ = new MotionPresetPanel(editor_, [this](bool model_changed) {
      canvas_->submit_scene();
      if (model_changed) sync_panels(); else timeline_->transport()->refresh();
    }, [this](QString error) { show_warning(std::move(error)); }, workspace_docks_->panelDock(QStringLiteral("motion")));
    motion_panel_->framePreview = [this](bool selected) {
      auto* graph = timeline_->transport()->curveEditor()->canvas(); graph->refresh(true);
      if (selected) graph->frameSelection(); else graph->frameAll();
    };
    motion_panel_->sideChanged = [this](vecto::core::MotionKeySide side) { timeline_->transport()->curveEditor()->setMotionKeySide(side); };
    timeline_->transport()->curveEditor()->motionSideChanged = [this](vecto::core::MotionKeySide side) { motion_panel_->setKeySide(side); };
    timeline_->transport()->curveEditor()->openMotionPanel = [this](vecto::core::MotionKeySide side) {
      motion_panel_->setKeySide(side);
      workspace_.right_dock_collapsed = false; apply_layout();
      workspace_docks_->activatePanel(QStringLiteral("motion"));
      motion_panel_->refresh();
      if (!smoke_) persist_layout();
    };
    status_bar_ = new StatusBar(*this, this);
    object_manager_->tree()->thumbnailActivated = [this](vecto::core::Uuid id) {
      if (editor_.session.document().find_text(id)) canvas_->begin_text_edit_object(id);
      else canvas_->frame_item(id);
    };
    object_manager_->tree()->thumbnailSelectionActive = [this] { return thumbnail_selection_available(); };
    object_manager_->tree()->thumbnailSelectionLoad = [this](vecto::core::Uuid id, Qt::KeyboardModifiers modifiers) {
      load_thumbnail_selection(id, modifiers);
    };
    if (progress) progress(QStringLiteral("Arranging workspace panels..."));
#include "desktop_docking_setup.inc"
    new HistoryShortcutFilter(this, [this](bool redo, QWidget* field) { navigate_history(redo, field); },
        [text = QPointer<QWidget>(&canvas_->text_editor_widget())](QWidget* widget) {
          return text && (widget == text || text->isAncestorOf(widget));
        });
    application_menus_->create({.header = *header_, .creation = *creation_actions_, .snap = *snap_control_,
                                .tool_rail = *tool_rail_, .object_manager = *object_manager_,
                                .attributes = *attributes_panel_, .swatches = *swatches_panel_, .docks = *workspace_docks_, .timeline = *timeline_});
    command_palette_->create(*header_, *tool_rail_);
    auto* rectangle_shortcut = new QAction(QStringLiteral("Create Rectangle (at root)"), this);
    rectangle_shortcut->setObjectName(QStringLiteral("CreateRootRectangle"));
    rectangle_shortcut->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+R")));
    addAction(rectangle_shortcut);
    hotkeys().bind_action(rectangle_shortcut, QStringLiteral("Create"));
    connect(rectangle_shortcut, &QAction::triggered, this, [this] {
      if (typing_context() || ime_composing_) return;
      const auto result = editor_.creation.create_rectangle(vecto::core::CreationMode::normal);
      if (!result.ok) show_warning(QString::fromStdString(result.message));
      else { canvas_->submit_scene(); sync_panels(); }
    });
#include "desktop_hotkeys_setup.inc"
