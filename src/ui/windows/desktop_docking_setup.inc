    object_manager_->arrange();
    creation_bar_->arrange();
    auto* attributes_layout = new QVBoxLayout(attributes_panel_);
    attributes_layout->setContentsMargins(4, 4, 4, 4);
    attributes_layout->addWidget(attributes_panel_->tabs());
    // Toolbars dock with a dot grip, no tab, never grouped into tabs.
    workspace_docks_->addToolbar(QStringLiteral("tools"), QStringLiteral("Tools"), tool_rail_,
        Qt::LeftDockWidgetArea, [this](Qt::Orientation) { return tool_rail_->content_size(); },
        [this](Qt::Orientation orientation) { tool_rail_->set_orientation(orientation); });
    workspace_docks_->addToolbar(QStringLiteral("create"), QStringLiteral("Create"), creation_bar_,
        Qt::RightDockWidgetArea, [this](Qt::Orientation) { return creation_bar_->sizeHint(); });
    workspace_docks_->addPanel(QStringLiteral("objects"), QStringLiteral("Object Manager"),
        ui_icon(u"logs", {18, 18}), object_manager_);
    workspace_docks_->addPanel(QStringLiteral("brushes"), QStringLiteral("Brushes"),
        ui_icon(u"paintbrush", {18, 18}), brush_panel_);
    file_explorer_ = new FileExplorerPanel({
        .open_file = [this](const QString& file) { open_explorer_file(file); },
        .document_path = [this] { return document_path_; }}, workspace_docks_->panelDock(QStringLiteral("explorer")));
    workspace_docks_->addPanel(QStringLiteral("explorer"), QStringLiteral("Explorer"),
        ui_icon(u"folder", {18, 18}), file_explorer_);
#ifdef VECTO_LINKED_IMAGES
    const auto place_asset = [this](const vecto::application::LibraryAsset& asset, vecto::core::CreationMode mode) {
      const auto file = QString::fromStdU16String(asset.file.u16string());
      const auto name = QString::fromStdString(asset.name);
      if (asset.is_native_selection()) { if (assets_panel_) assets_panel_->insert_native(asset, mode); }
      else if (asset.is_template()) open_document(file, true);
      else if (asset.file.extension() == ".svg" || asset.file.extension() == ".svgz") {
        if (import_svg_dialog(editor_, this, file, false, mode,
            QString::fromStdU16String(asset.resource_directory.u16string()), name)) {
          canvas_->frame_selected(1);
          sync_panels();
        }
      } else attributes_panel_->image_controls()->place_paths({file}, mode, name);
    };
    auto* assets = new AssetsPanel(place_asset, workspace_docks_->panelDock(QStringLiteral("assets")), {}, [this] {
      if (!editor_.session.document_open() || editor_.session.transaction_active() || editor_.session.text_edit())
        throw std::runtime_error("Finish the current edit before saving a document template");
      return editor_.document_for_save();
    }, [this](const QString& message) { show_status(message.simplified()); });
    assets_panel_ = assets;
    assets->bind_native_assets(editor_, [this] { canvas_->submit_scene(); sync_panels(); },
        [this](const QString& file) { return open_project(file, true); });
    attributes_panel_->set_save_pose_to_library(
        [assets](const vecto::core::Uuid& tag, const vecto::core::Uuid& pose) { assets->save_pose(tag, pose); });
    set_character_template_exporter([assets](const vecto::core::Uuid& id) { assets->save_character_template(id); });
    TimelineDrawingLane::set_library_actions({
        [assets](const vecto::core::Uuid& layer, std::optional<std::pair<std::int32_t, std::int32_t>> frames) {
          assets->save_drawings(layer, frames);
        },
        [assets, this] { assets->pick_drawings(this); }});
    install_asset_drop_target(*canvas_, place_asset);
    workspace_docks_->addPanel(QStringLiteral("assets"), QStringLiteral("Assets"),
        ui_icon(u"library", {18, 18}), assets);
#endif
    references_panel_ = new ReferencesPanel(editor_, [this] { sync_panels(); },
        [this] { workspace_docks_->activatePanel(QStringLiteral("objects")); }, workspace_docks_->panelDock(QStringLiteral("references")));
    workspace_docks_->addPanel(QStringLiteral("references"), QStringLiteral("References"),
        ui_icon(u"link", {18, 18}), references_panel_);
    attributes_panel_->set_relink_font_files([this](auto uses, const QString& path) { references_panel_->relink_uses(std::move(uses), path); });
#ifdef VECTO_ALEMBIC
    if (attributes_panel_->alembic_controls()) attributes_panel_->alembic_controls()->batch_relink = [this](auto edits, const QString& label) { references_panel_->prepare(std::move(edits), label); };
#endif
    workspace_docks_->addPanel(QStringLiteral("swatches"), QStringLiteral("Swatches"),
        ui_icon(u"swatch-book", {18, 18}), swatches_panel_);
    workspace_docks_->addPanel(QStringLiteral("materials"), QStringLiteral("Materials"),
        ui_icon(u"swatch-book", {18, 18}), attributes_panel_->materials_panel());
    workspace_docks_->addPanel(QStringLiteral("color"), QStringLiteral("Color"),
        ui_icon(u"palette", {18, 18}), color_panel_);
    // OUTPUT-005: every raster render setting of the active artboard at its own size.
    size_preview_panel_ = new SizePreviewPanel(editor_, [this] {
      if (auto* action = findChild<QAction*>(QStringLiteral("RenderSettings"))) action->trigger();
    }, workspace_docks_->panelDock(QStringLiteral("size_preview")));
    workspace_docks_->addPanel(QStringLiteral("size_preview"), QStringLiteral("Size Preview"),
        ui_icon(u"layout-grid", {18, 18}), size_preview_panel_);
    // The active artboard's printing plates on the canvas (pdf-export.md section 5).
    separations_preview_panel_ = new SeparationsPreviewPanel(canvas_->separation_preview(),
        workspace_docks_->panelDock(QStringLiteral("separations_preview")));
    workspace_docks_->addPanel(QStringLiteral("separations_preview"), QStringLiteral("Separation"),
        ui_icon(u"layers", {18, 18}), separations_preview_panel_);
    // MAT-007: the selected Material lit on a 3D mesh (procedural-materials.md 10).
    material_preview_panel_ = new MaterialPreviewPanel(editor_, workspace_docks_->panelDock(QStringLiteral("material_preview")));
    workspace_docks_->addPanel(QStringLiteral("material_preview"), QStringLiteral("3D Preview"),
        ui_icon(u"box", {18, 18}), material_preview_panel_);
    // Hidden until opened from View > Panels; a saved layout that knows it restores it.
    workspace_docks_->panel(QStringLiteral("material_preview"))->hide();
    // Docked beside the canvas, it ends above the bottom panel instead of running
    // the full window height: its native 3D view would draw over that panel.
    workspace_docks_->panel(QStringLiteral("material_preview"))->setProperty("workspaceAboveBottomPanel", true);
    workspace_docks_->addPanel(QStringLiteral("attributes"), QStringLiteral("Attributes"),
        ui_icon(u"wrench", {18, 18}), attributes_panel_);
    workspace_docks_->addPanel(QStringLiteral("motion"), QStringLiteral("Motion"),
        ui_icon(u"activity", {18, 18}), motion_panel_);
    // LF-2b: the Lens Designer, a non-dockable window opened by a Lens Flare's Edit Lens….
    lens_designer_ = new LensDesignerPanel(editor_, [this] {
      canvas_->submit_scene();
      sync_panels();
    }, [this](QString error) { show_warning(std::move(error)); }, this);
    set_lens_designer_opener([this](const vecto::core::EffectSelection& effect) {
      lens_designer_->open(effect);
      // The first opening centres the designer over the window; afterwards it opens
      // wherever it was last placed.
      place_lens_designer(*lens_designer_, *this);
      lens_designer_->show();
      lens_designer_->raise();
      lens_designer_->activateWindow();
    });
    workspace_docks_->resetPanels();
    workspace_docks_->viewportChanged = [this] { apply_layout(); };
    workspace_docks_->layoutEdited = [this] { if (!smoke_) persist_layout(); };
