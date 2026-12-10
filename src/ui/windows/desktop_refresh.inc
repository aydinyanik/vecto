void VectoWindow::sync_panels() { sync_panels(PanelSync{}); }
void VectoWindow::show_status(const QString& message) {
  if (status_bar_) status_bar_->show_message(message);
}
void VectoWindow::show_warning(const QString& message) {
  if (status_bar_) status_bar_->show_message(message, StatusTone::warning);
}
void VectoWindow::sync_panel_values() {
  const auto changes = shell_changes_.peek(editor_);
  const bool structure_changed = changes.reset || changes.topology || changes.selection || changes.active_artboard;
  if (canvas_->primitive_draw_active() && !structure_changed) sync_primitive_draw();
  else sync_panels({.value_preview = true});
}

// Drawing a primitive changes only its canvas image and its size and position. Press and release
// run the full sync. Refreshing every panel here repaints controls whose content did not change,
// each repaint commits the whole window, and the compositor then shows canvas frames late or not at all.
void VectoWindow::sync_primitive_draw() {
  record_breadcrumbs();
  if (const auto notice = editor_.session.take_notice(); !notice.empty()) show_warning(QString::fromStdString(notice));
  // Canvas first: the sample reaches the screen before any widget work.
  canvas_->update_overlays(nullptr, false);
  canvas_->submit_scene();
  refreshing_ = true;
  attributes_panel_->sync_primitive_draw(canvas_->node_tool_active());
  refreshing_ = false;
}

void VectoWindow::timeline_edited() {
  const bool position_preview = !motion_path_handle_full_refresh_ && timeline_ &&
      timeline_->transport()->curveEditor()->canvas()->streamingPositionTangents();
  if (motion_path_handle_preview_observer_) motion_path_handle_preview_observer_(true);
  if (!motion_path_handle_timings_) {
    if (position_preview) canvas_->prepare_motion_paths();
    else canvas_->submit_scene();
    sync_panels({.position_tangent_preview = position_preview});
    if (motion_path_handle_preview_observer_) motion_path_handle_preview_observer_(false);
    return;
  }
  QElapsedTimer timer; timer.start();
  QJsonObject submit, sections;
  if (position_preview) canvas_->prepare_motion_paths();
  else canvas_->submit_scene(&submit);
  const double submit_ms = timer.nsecsElapsed() / 1e6;
  sync_panels({.section_timings = &sections, .position_tangent_preview = position_preview});
  const double total_ms = timer.nsecsElapsed() / 1e6;
  motion_path_handle_timings_->insert("position_tangent_preview", position_preview);
  motion_path_handle_timings_->insert("callback_count",
      motion_path_handle_timings_->value("callback_count").toInt() + 1);
  motion_path_handle_timings_->insert(position_preview ? "path_prepare_ms" : "initial_submit_ms", submit_ms);
  motion_path_handle_timings_->insert("shell_refresh_ms", total_ms - submit_ms);
  motion_path_handle_timings_->insert("callback_ms", total_ms);
  motion_path_handle_timings_->insert("initial_submit_sections", submit);
  motion_path_handle_timings_->insert("refresh_sections", sections);
  if (motion_path_handle_preview_observer_) motion_path_handle_preview_observer_(false);
}

// Crash reports list the edits and documents leading up to a crash.
void VectoWindow::record_breadcrumbs() {
  if (const auto history = editor_.session.history_revision(); history != crumb_history_) {
    crumb_history_ = history;
    using vecto::ui::windows::CrashReporter;
    // The counts restart with each opened document, which is no Undo or Redo.
    const auto undo = editor_.session.undo_count(), redo = editor_.session.redo_count();
    if (undo > crumb_undo_) CrashReporter::record("Undo");
    else if (redo > crumb_redo_) CrashReporter::record("Redo");
    else CrashReporter::record(editor_.session.undo_label());
    crumb_undo_ = undo;
    crumb_redo_ = redo;
  }
  if (document_path_ != crumb_document_) {
    crumb_document_ = document_path_;
    vecto::ui::windows::CrashReporter::record(("Document " + QFileInfo(document_path_).fileName()).toStdString());
  }
}

void VectoWindow::sync_panels(PanelSync sync) {
  record_breadcrumbs();
  if (const auto notice = editor_.session.take_notice(); !notice.empty()) show_warning(QString::fromStdString(notice));
  auto* const section_timings = sync.section_timings;
  const bool position_tangent_preview = sync.position_tangent_preview;
  const bool value_preview = sync.value_preview;
  // Detached color pickers read the document editing profile and the active
  // artboard's output profile from this window.
  const QString color_profile = QString::fromLatin1(
      vecto::core::color_profile_name(editor_.session.document().color.color_profile()).data());
  if (property(kDocumentColorProfileProperty).toString() != color_profile)
    setProperty(kDocumentColorProfileProperty, color_profile);
  const auto* output_board = editor_.session.document().find_artboard(editor_.session.active_artboard_id());
  const QString output_profile = output_board && output_board->settings.output_icc ? QStringLiteral("icc")
      : output_board && output_board->settings.output_profile
      ? QString::fromLatin1(vecto::core::color_profile_name(*output_board->settings.output_profile).data())
      : color_profile;
  if (property(kOutputColorProfileProperty).toString() != output_profile)
    setProperty(kOutputColorProfileProperty, output_profile);
  if (application_menus_->proof_preview()) application_menus_->proof_preview()->sync();  // Proof setup edits, undo/redo and document open.
  const auto& cmyk_profile = editor_.session.document().color.cmyk_profile();
  setProperty(kDocumentCmykProfileDigestProperty, cmyk_profile ? QString::fromStdString(cmyk_profile->sha256) : QString{});
  // ICC-008: UI-thread pickers and swatches present CMYK through the document profile.
  // Named inks present through their Spot swatch alternates (pdf-export.md 4.2).
  auto inks = vecto::core::document_ink_table(editor_.session.document());
  if (!ui_ink_table_ || !(*inks == *ui_ink_table_)) {
    ui_ink_table_ = std::move(inks);
    ui_cmyk_scope_.reset(); ui_cmyk_scope_.emplace(ui_cmyk_converter_, ui_ink_table_);
  }
  if (auto cmyk = vecto::core::document_cmyk_converter(editor_.session.document()); cmyk != ui_cmyk_converter_) {
    ui_cmyk_scope_.reset(); ui_cmyk_converter_ = cmyk; ui_cmyk_scope_.emplace(std::move(cmyk), ui_ink_table_);
    const auto& icc = editor_.session.document().color.cmyk_profile();
    setProperty(kDocumentCmykProfileProperty, ui_cmyk_converter_ && icc ? QString::fromStdString(
        icc->description.empty() ? icc->sha256.substr(0, 12) : icc->description) : QString{});
  }
  // Value previews keep all sampled fields live, but retain the shell structure.
  // A changed selection, session, artboard or topology (including
  // primitive-to-path conversion) falls back to the normal structural refresh.
  const auto shell_changes = shell_changes_.peek(editor_);
  const bool retain_value_ui = value_preview && object_manager_->tree()->model()->rowCount() && !shell_changes.reset &&
      !shell_changes.topology && !shell_changes.selection && !shell_changes.active_artboard;
  const bool retain_tangent_ui = position_tangent_preview && !motion_path_handle_full_shell_;
  const bool retain_structure = retain_value_ui || retain_tangent_ui;
  // Opt-in wall-time attribution for the existing desktop stress fixture only.
  QElapsedTimer section_timer;
  if (section_timings) { *section_timings = {}; section_timer.start(); }
  const auto section = [&](const char* name) {
    if (!section_timings) return;
    const double elapsed = section_timer.nsecsElapsed() / 1e6;
    section_timings->insert(QString::fromLatin1(name), elapsed);
    section_timer.restart();
  };
  const auto refresh_canvas = [&] {
#ifdef _WIN32
    // A selection repaints panels and, with the playback cache valid, redraws the whole
    // canvas. Windows' GDI flush of those panels waits for the GPU, so a heavy canvas frame
    // submitted first would freeze them. Queue a selection-only canvas frame behind them.
    const bool selection_only = (shell_changes.selection || shell_changes.subselection) &&
        !shell_changes.reset && !shell_changes.topology && !shell_changes.document &&
        !shell_changes.active_artboard && !shell_changes.time;
    canvas_->set_defer_overlay_submit(selection_only && !position_tangent_preview && !value_preview);
#endif
    canvas_->update_overlays(section_timings, !position_tangent_preview && !value_preview);
#ifdef _WIN32
    canvas_->set_defer_overlay_submit(false);
#endif
    // Submit exactly once with synchronized canvas controls and overlays. Edited
    // tracks can target unselected owners, so overlay inequality is insufficient.
    if (position_tangent_preview || value_preview) canvas_->submit_scene(section_timings);
    section("canvas_overlays");
  };
  const bool canvas_first = retain_value_ui && canvas_->primitive_tool_active();
  // Inactive tabs are sampled on activation. Use the active page, rather than
  // child visibility, so collapsed sections still receive current values.
  // Structural refreshes also skip panels on hidden attribute pages; they stay
  // dirty until a later refresh finds them on the active page (tab activation
  // refreshes, and tab configuration below re-checks earlier skipped panels).
  attributes_panel_->begin_sync(retain_value_ui);
  refreshing_ = true;
  // Show the latest primitive size before refreshing timeline/inspector widgets.
  // Keep their values live in this same turn without adding that work to the
  // pointer-to-present latency or submitting the same sample again afterwards.
  if (canvas_first) refresh_canvas();
  if(brush_panel_)brush_panel_->refresh();
  if(swatches_panel_)swatches_panel_->refresh();
  if(color_panel_)color_panel_->refresh();
  if (lens_designer_) lens_designer_->refresh();
  vecto::ui::windows::refresh_retarget_windows();
  if(tool_rail_->swatches())tool_rail_->swatches()->update();
  section("brush_panel");
#include "desktop_source_refresh.inc"
  section("images");
  attributes_panel_->sync_physics_and_nodes(section);
  if (!retain_value_ui && snap_control_) snap_control_->sync();
  if (!retain_value_ui) {
    const auto roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
    alignment_control_->sync(roots.size());
    transform_control_->sync(roots.size());
  }
  if (!retain_value_ui) context_->sync_pivot();
  const QString document_name = document_path_.isEmpty()
      ? QStringLiteral("Untitled") : QFileInfo(document_path_).fileName();
  header_->sync_title(document_name, editor_);
  if (projects_) projects_->sync();
  setWindowTitle(document_name + (editor_.session.dirty() ? QStringLiteral(" *") : QString{}) +
                 QStringLiteral(" — Vecto"));
  section("shell_toolbar");
  if (timeline_) timeline_->sync(section_timings, retain_tangent_ui);
  section("transport");
  if (motion_panel_ && (!retain_value_ui || motion_panel_->isVisible())) motion_panel_->refresh();
  section("motion_panel");
  if (command_palette_->popup())
    command_palette_->popup()->setActiveArtboard(editor_.session.active_artboard_id().text());
  auto* history_focus = QApplication::focusWidget();
  const bool can_undo = editor_.session.undo_size() != 0 || editor_.session.transaction_active() ||
      editor_.session.text_edit().has_value() || local_text_history(history_focus, false, false);
  const bool can_redo = editor_.session.redo_size() != 0 || local_text_history(history_focus, true, false);
  header_->set_history_available(can_undo, can_redo);
  if (application_menus_->undo_action()) application_menus_->undo_action()->setEnabled(can_undo);
  if (application_menus_->redo_action()) application_menus_->redo_action()->setEnabled(can_redo);
  if (application_menus_->delete_action())
    application_menus_->delete_action()->setEnabled(!editor_.session.selection().ordered.empty() && !editor_.session.text_edit());
  if (application_menus_->convert_action()) application_menus_->convert_action()->setEnabled(std::ranges::any_of(
      editor_.session.selection().ordered, [&](const auto& id) {
        const auto* generator = editor_.session.document().find_generate_modifier(id);
        if (generator && generator->kind == vecto::core::GenerateModifierKind::image_trace) return true;
        return editor_.session.document().find_primitive(id) ||
            editor_.session.document().find_text(id) || vecto::core::is_knife(editor_.session.document(), id);
      }));
  if (application_menus_->convert_glyphs_action())
    application_menus_->convert_glyphs_action()->setEnabled(selection_has_text(editor_));
  if (application_menus_->merge_curves_action())
    application_menus_->merge_curves_action()->setEnabled(selection_can_merge_curves(editor_));
  for (auto* rasterize : {application_menus_->rasterize_action(), application_menus_->rasterize_copy_action()})
    if (rasterize) rasterize->setEnabled(branch_rasterizer_available() && !selected_visual_objects(editor_).empty() &&
                                         !editor_.session.text_edit());
  if (application_menus_->apply_scale_action())
    application_menus_->apply_scale_action()->setEnabled(selection_can_apply_scale(editor_));
  if (creation_actions_->create_instance_action())
    creation_actions_->create_instance_action()->setEnabled(!editor_.session.selection().ordered.empty());
  // Position-only tangent streaming cannot change these authored/sample values,
  // selection, frame or their animation indicators. All other routes resync them.
  if (!position_tangent_preview) {
    object_manager_->sync_selection_state();
  }
  section("commands_compositing");
  const QSignalBlocker manager_signals(object_manager_->tree());
  // Value previews keep the hierarchy rows and refresh their values; tangent
  // previews skip the hierarchy, whose cursor reports the edits on the next sync.
  if (!retain_tangent_ui || !object_manager_->tree()->model()->rowCount())
    object_manager_->tree()->syncRows(retain_value_ui, shell_changes.selection && !sync.viewport_selection);
  section("object_manager_rows");
  if (!retain_structure) creation_actions_->sync_selection();
  if (!retain_structure) (void)shell_changes_.take(editor_);
  section("object_manager");
  attributes_panel_->sync_artboard();
  if(const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id());
      board && property("displayLengthUnit")!=QVariant(static_cast<int>(board->settings.unit))) {
    setProperty("displayLengthUnit",static_cast<int>(board->settings.unit));
    for(auto* field:findChildren<QDoubleSpinBox*>())
      if(auto* numeric=dynamic_cast<vecto::ui::ScrubbableDoubleSpinBox*>(field);
          numeric && field->property("lengthProperty").toBool()) numeric->setLengthUnit(board->settings.unit);
  }
  section("artboard_controls");
  const auto common_property = [this](std::string_view id)
      -> std::optional<vecto::core::PropertyDescriptor> {
    const std::string_view prefixes[]{id};
    const auto values = editor_.properties.common_properties({}, prefixes);
    const auto found = std::ranges::find(values, std::string(id),
                                         &vecto::core::PropertyDescriptor::id);
    return found == values.end() ? std::nullopt : std::optional{*found};
  };
  if (!position_tangent_preview) {
    quick_fields_->sync_values(common_property);
  }
  section("quick_properties");
  context_->sync_booleans();
  const bool text_selected = editor_.session.selection().primary &&
      editor_.session.document().find_text(*editor_.session.selection().primary);
  const auto blend_roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
  bool blend_eligible = blend_roots.size() >= 2;
  QString blend_hint = QStringLiteral("Select two or more geometry objects, or click two sources");
  const auto blend_source_kind = [&](const vecto::core::Uuid& id) {
    const auto kind = editor_.session.document().node_kind(id);
    return kind && vecto::core::is_blend_source_kind(*kind);
  };
  if (blend_eligible) {
    blend_eligible = std::ranges::all_of(blend_roots, blend_source_kind);
    blend_hint = blend_eligible
        ? QStringLiteral("Create a nondestructive live Blend")
        : QStringLiteral("Blend sources must be geometry objects");
  }
  // Keep the command actionable so an incompatible selection produces the
  // precise Editor diagnostic instead of making the tool appear unresponsive.
  tool_rail_->blend_tool()->setEnabled(true);
  tool_rail_->blend_tool()->setChecked(canvas_->blend_tool_active());
  creation_actions_->create_blend_action()->setEnabled(true);
  tool_rail_->blend_tool()->setProperty("blendEligible", blend_eligible);
  tool_rail_->blend_tool()->setToolTip(QStringLiteral("Blend tool · ") + blend_hint);
  creation_actions_->create_blend_action()->setToolTip(QStringLiteral("Blend · ") + blend_hint);
  const auto* selected_generate = editor_.session.selection().primary
      ? editor_.session.document().find_generate_modifier(*editor_.session.selection().primary) : nullptr;
  const bool generate_selected = selected_generate &&
      !vecto::core::clones_child_sources(selected_generate->kind);
  const bool cloner_selected = selected_generate &&
      vecto::core::clones_child_sources(selected_generate->kind);
  const bool point_cloud_selected = editor_.session.selection().primary &&
      editor_.session.selection().ordered.size() == 1 &&
      editor_.session.document().find_point_cloud(*editor_.session.selection().primary);
  if (!point_cloud_selected && canvas_->point_cloud_tool_active())
    canvas_->activate_move_tool();
  const bool point_cloud_active = point_cloud_selected &&
      canvas_->point_cloud_tool_active();
  tool_rail_->point_cloud_tool()->setEnabled(true);
  tool_rail_->point_cloud_tool()->setChecked(point_cloud_active);
  attributes_panel_->sync_point_tags();
  if (!retain_structure) {
    attributes_panel_->configure_and_expose();
  }
  attributes_panel_->sync_animation_tracks();
  section("context_attribute_tabs");
  const bool shape_builder_active = canvas_->shape_builder_tool_active();
  const bool corner_active = canvas_->corner_tool_active();
  const bool pencil_active = canvas_->pencil_tool_active();
  const bool stroke_width_active = canvas_->stroke_width_tool_active();
  const bool gradient_active = canvas_->gradient_tool_active();
  const bool artistic_text_active = canvas_->artistic_text_tool_active();
  if (!retain_tangent_ui) {
    artistic_text_context_->refresh(artistic_text_active);
  }
  const bool stroke_available = std::ranges::any_of(editor_.session.selection().ordered,
      [&](const auto& id) { return Slice005Controls::editable_vector_appearance(editor_.session.document(), id) != nullptr; });
  // The Paint Brush tool's Color Mixer owns the upper row instead.
  const bool paint_brush_active = canvas_->paint_brush_tool_active();
  const bool appearance_available = !shape_builder_active && !corner_active &&
      !pencil_active && !paint_brush_active && stroke_available;
  const bool pencil_stroke_context = pencil_active && !canvas_->knife_tool_active() && !canvas_->blob_brush_tool_active() &&
      !canvas_->twirl_tool_active();
  const bool trail_only = !editor_.session.selection().ordered.empty() && std::ranges::all_of(
      editor_.session.selection().ordered, [&](const auto& id) {
        const auto* generate = editor_.session.displayed_document().find_generate_modifier(id);
        return generate && generate->kind == vecto::core::GenerateModifierKind::trail;
      });
  quick_fields_->sync_visibility(appearance_available, trail_only, text_selected, pencil_stroke_context,
                                  stroke_available);
  field_quick_context_->sync(!stroke_available && !shape_builder_active && !corner_active &&
      !pencil_active && !paint_brush_active && !canvas_->pixel_selection_tool_active() && !canvas_->fill_tool_active());
  rig_setup_button_->sync();
  {
    // The Pixel Select bar shows these itself; painting tools own the upper row.
    const bool splat_mesh = SplatMeshActions::target(editor_) && !canvas_->pixel_selection_tool_active() &&
        !shape_builder_active && !corner_active && !pencil_active && !paint_brush_active &&
        !canvas_->fill_tool_active();
    const bool was_hidden = splat_mesh_context_->isHidden();
    splat_mesh_context_->setVisible(splat_mesh);
    if (splat_mesh) {
      splat_mesh_context_->refresh();
      splat_mesh_context_->raise();
      if (was_hidden) apply_layout();
    }
  }
  section("context_quick_fields");
  context_->set_text_bar_visible(!shape_builder_active && !corner_active &&
                                 !pencil_active && !paint_brush_active && text_selected);
  if (canvas_->blob_brush_tool_active()) {
    const auto& primary = editor_.session.selection().primary;
    const auto fill = primary ? editor_.pencil.blob_fill_color(*primary) : std::nullopt;
    pencil_context_->follow_selected_fill(fill ? std::optional{std::pair{*primary, *fill}} : std::nullopt);
  }
  pencil_context_->sync(pencil_active, canvas_->knife_tool_active(), canvas_->blob_brush_tool_active(),
                        canvas_->twirl_tool_active());
  const bool node_active = canvas_->node_tool_active();
  const bool pencil_path_selected =
      ((pencil_active && !canvas_->knife_tool_active() && !canvas_->twirl_tool_active()) || node_active) &&
      std::ranges::any_of(editor_.session.selection().ordered, [this](const auto& id) {
        return editor_.session.document().find_path(id) != nullptr;
      });
  const bool cleanup_was_hidden = pencil_cleanup_context_->isHidden();
  const int cleanup_hint = pencil_cleanup_context_->sizeHint().width();
  pencil_cleanup_context_->sync(pencil_path_selected, editor_.session.selection().primary &&
      editor_.session.document().find_path(*editor_.session.selection().primary),
      !canvas_->blob_brush_tool_active() && !node_active,
      std::ranges::any_of(editor_.session.selected_path_components(), [](const auto& point) {
        return point.component == vecto::core::PathComponent::anchor;
      }));
  // Blob Brush and Node hide Recognize Shapes; refit the strip when its contents change.
  if (!pencil_cleanup_context_->isHidden() &&
      (cleanup_was_hidden || pencil_cleanup_context_->sizeHint().width() != cleanup_hint)) apply_layout();
  if (pencil_active) pencil_context_->raise();
  if (pencil_path_selected) pencil_cleanup_context_->raise();
  tween_context_->sync();
  {
    const bool was_hidden = pen_point_context_->isHidden();
    pen_point_context_->sync(canvas_->pen_tool_active());
    if (!pen_point_context_->isHidden()) {
      if (was_hidden) apply_layout();
      pen_point_context_->raise();
    }
  }
  {
    // Its fields are built on sync; size the strip to them once they exist.
    const bool was_hidden = mask_quick_context_->isHidden();
    const int hint = mask_quick_context_->sizeHint().width();
    mask_quick_context_->sync();
    if (!mask_quick_context_->isHidden()) {
      if (was_hidden || mask_quick_context_->sizeHint().width() != hint ||
          mask_quick_context_->width() < mask_quick_context_->minimumSizeHint().width()) apply_layout();
      mask_quick_context_->raise();
    }
  }
  shape_builder_context_->setVisible(shape_builder_active);
  point_cloud_context_->setVisible(point_cloud_active);
  refresh_paint_field_context();
  if (point_cloud_active) {
    (void)point_cloud_context_->refresh();
    point_cloud_context_->raise();
  }
  gradient_context_->refresh();
  shape_builder_context_->refresh();
  if (!retain_tangent_ui && (!retain_value_ui || text_selected)) context_->refresh_text_bar();
  section("context_controls");
  attributes_panel_->sync_pages({.section = section,
                                 .section_timings = section_timings,
                                 .retain_tangent_ui = retain_tangent_ui,
                                 .transform_tangent_preview = position_tangent_preview &&
                                     !motion_path_handle_transform_full_feedback_,
                                 .text_selected = text_selected,
                                 .generate_selected = generate_selected,
                                 .cloner_selected = cloner_selected,
                                 .point_cloud_selected = point_cloud_selected});
  section("object_properties");
  appearance_settings_popover_->refresh();
  section("appearance_popover");
  tool_rail_->sync_tools();
  status_bar_->sync();
  object_manager_->tree()->hierarchyModel().setWarning(editor_.evaluation.evaluation_warning());
  refreshing_ = false;
  section("status_tools");
  if (!canvas_first) refresh_canvas();
  // Value/tangent previews retain shell structure; avoid repeating geometry, stacking
  // and button setup on every edit. Resize events still apply layout directly.
  if (!retain_structure) apply_layout();
  section("layout");
}
