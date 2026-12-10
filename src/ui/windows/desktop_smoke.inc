  void run_artistic_text_interaction_smoke();
  bool exercise_artboard_rows(bool require_visibility) {
    activateWindow();
    raise();
    // The public QApplication::setActiveWindow is deprecated; this is what it forwards to.
    QApplicationPrivate::setActiveWindow(this);
    QApplication::processEvents();
    const int count = object_manager_->tree()->model()->rowCount();
    bool passed = count == 32;
    auto activate = [&](int index, int key) {
      const auto item = object_manager_->tree()->model()->index(index, 0);
      const auto id = item.data(Qt::UserRole).toString().toStdString();
      object_manager_->tree()->setCurrentIndex(item);
      object_manager_->tree()->scrollTo(item, QAbstractItemView::EnsureVisible);
      object_manager_->tree()->setFocus(Qt::OtherFocusReason);
      QApplication::processEvents();
      const auto visible = object_manager_->tree()->visualRect(item);
      bool result = !require_visibility || visible.intersects(object_manager_->tree()->viewport()->rect());
      QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
      QApplication::sendEvent(object_manager_->tree(), &press);
      QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
      QApplication::sendEvent(object_manager_->tree(), &release);
      QApplication::processEvents();
      result &= editor_.session.active_artboard_id().text() == id;
      result &= workspace_.active_panel == vecto::application::Panel::attributes &&
                attributes_panel_->isVisible() && attributes_panel_->artboard_controls()->isVisible();
      if (!result) {
        std::fprintf(stderr, "artboard row smoke failed: index=%d visible=%d active=%d panel=%d attrs=%d\n",
                     index, !visible.isEmpty(), editor_.session.active_artboard_id().text() == id,
                     static_cast<int>(workspace_.active_panel), attributes_panel_->artboard_controls()->isVisible());
      }
      return result;
    };
    for (int index = 0; index < count; ++index) {
      passed &= activate(index, index % 2 == 0 ? Qt::Key_Return : Qt::Key_Space);
    }
    const auto last = editor_.session.document().artboards().back().id;
    passed &= editor_.artboards.activate_artboard(last).ok;
    canvas_->submit_scene();
    sync_panels();
    return passed;
  }

  bool exercise_lifecycle_controls() {
    const auto target = editor_.session.document().artboards().back().id;
    const auto history = editor_.session.undo_size();
    bool passed = true;
    const auto check = [&passed](bool condition, const char* name) {
      if (!condition) std::fprintf(stderr, "slice001 lifecycle failed: %s\n", name);
      passed &= condition;
    };
    check(editor_.artboards.activate_artboard(target).ok, "activate target");
    workspace_.active_panel = vecto::application::Panel::attributes;
    sync_panels();
    // Look the fields up after sync_panels: the artboard page may be built lazily.
    // A reduced viewport force-collapses the right dock, and structural syncs
    // skip hidden pages, so the fields could still hold an earlier artboard's
    // draft. Refresh them as showing the page would, and edit the inspector's
    // own fields rather than another window's (the preset dialog has a pair).
    auto* board_controls = attributes_panel_->artboard_controls();
    if (board_controls) board_controls->refresh();
    auto* board_width = board_controls
        ? board_controls->findChild<QDoubleSpinBox*>(QStringLiteral("artboardWidth")) : nullptr;
    auto* board_height = board_controls
        ? board_controls->findChild<QDoubleSpinBox*>(QStringLiteral("artboardHeight")) : nullptr;
    if (!board_width || !board_height || !artboard_menu_) {
      std::fprintf(stderr, "slice001 lifecycle failed: controls width=%d height=%d menu=%d\n",
                   board_width != nullptr, board_height != nullptr, artboard_menu_ != nullptr);
      return false;
    }
    const auto* board = editor_.session.document().find_artboard(target);
    const double requested_width = board->width + 17.0;
    const double requested_height = board->height + 9.0;
    // Each field publishes on its own editingFinished; committing Height alone
    // refreshes Width back to the stored value, so finish Width first.
    board_width->setValue(requested_width);
    QMetaObject::invokeMethod(board_width, "editingFinished", Qt::DirectConnection);
    board_height->setValue(requested_height);
    QMetaObject::invokeMethod(board_height, "editingFinished", Qt::DirectConnection);
    const auto* resized = editor_.session.document().find_artboard(target);
    const bool size_applied = resized && resized->width == requested_width &&
        resized->height == requested_height;
    if (!size_applied) {
      std::fprintf(stderr,
          "slice001 lifecycle failed: size applied=%.3fx%.3f requested=%.3fx%.3f\n",
          resized ? resized->width : -1.0, resized ? resized->height : -1.0,
          requested_width, requested_height);
    }
    passed &= size_applied;
    const auto history_after_size = editor_.session.undo_size();
    check(history_after_size > history, "size edit recorded undo");
    check(editor_.artboards.rename_artboard(target, "Smoke Renamed").ok, "rename");
    check(editor_.artboards.reorder_artboard(target, 30).ok, "reorder");
    check(editor_.session.document().artboards()[30].id == target, "reordered to index 30");
    if (editor_.session.undo_size() != history_after_size + 2) {
      std::fprintf(stderr, "slice001 lifecycle failed: undo=%zu expected=%zu\n",
                   static_cast<std::size_t>(editor_.session.undo_size()),
                   static_cast<std::size_t>(history_after_size + 2));
      passed = false;
    }
    header_->undo_button()->click();
    check(editor_.session.document().artboards().back().id == target, "undo reorder");
    header_->redo_button()->click();
    check(editor_.session.document().artboards()[30].id == target, "redo reorder");
    check(editor_.artboards.delete_artboard(target).ok, "delete");
    check(editor_.session.document().artboards().size() == 31, "31 after delete");
    header_->undo_button()->click();
    check(editor_.session.document().artboards().size() == 32, "32 after undo delete");
    check(editor_.artboards.activate_artboard(target).ok, "reactivate target");
    const auto* target_board = editor_.session.document().find_artboard(target);
    const bool has_child = target_board && !target_board->children.empty();
    check(has_child, "restored artboard has a child");
    if (has_child) {
      check(editor_.session.set_selection(target_board->children.front()).ok, "select child");
    }
    canvas_->submit_scene();
    sync_panels();
    return passed;
  }

  bool exercise_slice002_rich_text_widget_edit();
  bool exercise_slice002_portable_font_styles();
  bool exercise_slice002_area_text_canvas_drag();
  bool exercise_transform_overlay_and_drag_anchor() {
    if (slice001_smoke_ || slice002_smoke_ || !editor_.session.selection().primary) return true;
    if (editor_.tools.widget_mode() != vecto::core::CanvasWidgetMode::transform_box) {
      editor_.tools.activate_or_toggle_move_select();
      canvas_->update_overlays();
    }
    const auto id = *editor_.session.selection().primary;
    const auto* before = editor_.session.document().transform_of(id);
    auto* box = &canvas_->selection_overlay();
    auto* text_editor = &canvas_->text_editor_widget();
    if (!before || !box || !box->overlay_visible() || !text_editor) return false;
    const auto position = before->position;
    const auto history = editor_.session.undo_size();
    // The press must land inside the box, clear of its edge and corner handles.
    // A strongly zoomed-out view (field interactions can leave one) shrinks the
    // box until that press resizes instead of moving, so fit the view first.
    constexpr int kMinimumDragBox = 96;
    if (box->selection_geometry().width() < kMinimumDragBox ||
        box->selection_geometry().height() < kMinimumDragBox / 2) {
      auto view = canvas_->project_view();
      std::fprintf(stderr,
          "transform drag anchor: box %dx%d too small at zoom=%.4f fit=%.1fx%.1f "
          "pan=%.1f,%.1f canvas=%dx%d; fitting the view\n",
          box->selection_geometry().width(), box->selection_geometry().height(),
          view.camera.zoom, view.camera.fit_width, view.camera.fit_height,
          view.camera.pan.x, view.camera.pan.y, canvas_->width(), canvas_->height());
      view.camera = {};
      view.fitted = true;
      canvas_->restore_project_view(view);
      canvas_->update_overlays();
      QApplication::processEvents();
    }
    const QRect selection_box = box->selection_geometry();
    const QPointF point(selection_box.left() + selection_box.width() * 0.25,
                        selection_box.center().y());
    const QPointF final = point + QPointF(41.0, 27.0);
    // Project through the canvas's own camera: earlier smokes (field
    // interactions) can leave the view zoomed or panned.
    const auto projection = vecto::core::make_canvas_projection(
        editor_.frame.scene().artboard_bounds, canvas_->width(), canvas_->height(),
        canvas_->devicePixelRatioF(), canvas_->project_view().camera);
    const auto start_world = projection.view_to_world({point.x(), point.y()});
    const auto final_world = projection.view_to_world({final.x(), final.y()});
    const auto* owner = editor_.session.document().owning_artboard(id);
    const auto start_local = owner
        ? vecto::core::inverse_transformed_point(start_world, owner->transform) : std::nullopt;
    const auto final_local = owner
        ? vecto::core::inverse_transformed_point(final_world, owner->transform) : std::nullopt;
    const vecto::core::Point offset = start_local
        ? vecto::core::Point{position.x - start_local->x, position.y - start_local->y}
        : vecto::core::Point{};
    QMouseEvent press(QEvent::MouseButtonPress, point, canvas_->mapToGlobal(point.toPoint()),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &press);
    const auto pointer_before = canvas_->pointer_frame_metrics();
    const auto renderer_before = canvas_->metrics();
    std::vector<double> dispatch_us;
    for (int index = 1; index <= 60; ++index) {
      const QPointF sample = point + (final - point) * (static_cast<double>(index) / 60.0);
      QMouseEvent move(QEvent::MouseMove, sample, canvas_->mapToGlobal(sample.toPoint()),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QElapsedTimer elapsed; elapsed.start();
      QApplication::sendEvent(canvas_, &move);
      dispatch_us.push_back(elapsed.nsecsElapsed() / 1000.0);
    }
    QMouseEvent release(QEvent::MouseButtonRelease, final, canvas_->mapToGlobal(final.toPoint()),
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &release);
    QApplication::processEvents();
    const auto pointer_after = canvas_->pointer_frame_metrics();
    const auto renderer_after = canvas_->metrics();
    std::ranges::sort(dispatch_us);
    const auto percentile = [&](double quantile) {
      const auto index = static_cast<std::size_t>(std::ceil(quantile * dispatch_us.size())) - 1;
      return dispatch_us[std::min(index, dispatch_us.size() - 1)];
    };
    const auto applied = pointer_after.updates_applied - pointer_before.updates_applied;
    const auto submissions = renderer_after.gpu_submissions - renderer_before.gpu_submissions;
    qInfo("VECTO_DRAG_COALESCING samples=60 applied=%llu submissions=%llu p50_us=%.3f p95_us=%.3f",
          static_cast<unsigned long long>(applied),
          static_cast<unsigned long long>(submissions), percentile(0.50), percentile(0.95));
    std::fprintf(stderr,
        "VECTO_DRAG_COALESCING samples=60 applied=%llu submissions=%llu p50_us=%.3f p95_us=%.3f\n",
        static_cast<unsigned long long>(applied),
        static_cast<unsigned long long>(submissions), percentile(0.50), percentile(0.95));
    const auto* after = editor_.session.document().transform_of(id);
    const bool frame_bounded = pointer_after.samples_received - pointer_before.samples_received == 61 &&
        applied <= 2 && submissions <= 3;
    const bool anchor = after && final_local && frame_bounded &&
        std::abs(after->position.x - (final_local->x + offset.x)) < 1e-6 &&
        std::abs(after->position.y - (final_local->y + offset.y)) < 1e-6 &&
        editor_.session.undo_size() == history + 1;
    if (!anchor) {
      std::fprintf(stderr,
          "transform drag anchor: moved=%d local=%d position=%.6f,%.6f expected=%.6f,%.6f "
          "undo=%zu expected=%zu\n",
          after != nullptr, final_local.has_value(),
          after ? after->position.x : 0.0, after ? after->position.y : 0.0,
          final_local ? final_local->x + offset.x : 0.0,
          final_local ? final_local->y + offset.y : 0.0,
          static_cast<std::size_t>(editor_.session.undo_size()),
          static_cast<std::size_t>(history + 1));
    }
    (void)editor_.session.undo(); canvas_->submit_scene(); canvas_->update_overlays();
    const auto* restored_after_drag = editor_.session.document().transform_of(id);
    bool scale_handle = false;
    bool rotate_handle = false;
    bool oriented_box = false;
    bool rotated_resize = false;
    bool opposite_anchor = false;
    bool free_corner = false;
    bool alt_center = false;
    bool shift_proportion = false;
    bool movable_pivot = false;
    bool resize_keeps_pivot = false;
    bool rotate_uses_pivot = false;
    bool pivot_escape = false;
    bool handle_cursors = false;
    if (restored_after_drag) {
      const auto starting_scale = restored_after_drag->scale;
      const auto starting_rotation = restored_after_drag->rotation;
      const auto* starting_rectangle = editor_.session.document().find_primitive(id);
      const double starting_width = starting_rectangle ? starting_rectangle->width : 0.0;
      if (const auto east = canvas_->transform_handle_geometry(3)) {
        const QPointF local = east->center();
        QMouseEvent handle_press(QEvent::MouseButtonPress, local,
                                 canvas_->mapToGlobal(local.toPoint()), Qt::LeftButton,
                                 Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &handle_press);
        const QPointF moved = local + QPointF(24.0, 0.0);
        const QPoint moved_global = canvas_->mapToGlobal(moved.toPoint());
        QMouseEvent handle_move(QEvent::MouseMove, moved, moved_global,
                                 Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &handle_move);
        QMouseEvent handle_release(QEvent::MouseButtonRelease, moved,
                                    moved_global, Qt::LeftButton,
                                    Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &handle_release);
        const auto* scaled = editor_.session.document().transform_of(id);
        const auto* resized = editor_.session.document().find_primitive(id);
        scale_handle = scaled && (scaled->scale.x != starting_scale.x ||
            (resized && resized->width != starting_width));
        (void)editor_.session.undo(); canvas_->submit_scene(); canvas_->update_overlays();
      }
      if (const auto rotate = canvas_->transform_handle_geometry(8)) {
        const QPointF local = rotate->center();
        QMouseEvent handle_press(QEvent::MouseButtonPress, local,
                                 canvas_->mapToGlobal(local.toPoint()), Qt::LeftButton,
                                 Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &handle_press);
        const QPointF pivot = box->selection_geometry().center();
        const QPointF target_parent(pivot.x() + 40.0, pivot.y());
        const QPoint moved_global = canvas_->mapToGlobal(target_parent.toPoint());
        QMouseEvent handle_move(QEvent::MouseMove, target_parent, moved_global,
                                 Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &handle_move);
        QMouseEvent handle_release(QEvent::MouseButtonRelease, target_parent,
                                    moved_global, Qt::LeftButton,
                                    Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &handle_release);
        const auto* rotated = editor_.session.document().transform_of(id);
        rotate_handle = rotated && rotated->rotation != starting_rotation;
        (void)editor_.session.undo(); canvas_->submit_scene(); canvas_->update_overlays();
      }
      const auto rotated = exercise_rotated_transform_overlay_regression(
          *canvas_, editor_, id, starting_rotation);
      oriented_box = rotated.oriented_box;
      rotated_resize = rotated.local_axis_resize;
      opposite_anchor = rotated.opposite_anchor_fixed;
      free_corner = rotated.unconstrained_corner;
      alt_center = rotated.alt_center_resize;
      shift_proportion = rotated.shift_proportional;
      movable_pivot = rotated.movable_pivot;
      resize_keeps_pivot = rotated.resize_retains_pivot;
      rotate_uses_pivot = rotated.rotation_uses_pivot;
      pivot_escape = rotated.pivot_escape_restores;
      handle_cursors = rotated.appropriate_cursors;
    }
    int visible_handles{};
    for (std::size_t index = 0; index < 10; ++index) {
      visible_handles += canvas_->transform_handle_geometry(index).has_value() ? 1 : 0;
    }
    const bool handles = editor_.tools.widget_mode() != vecto::core::CanvasWidgetMode::transform_box ||
        visible_handles == 10;
    const bool text_overlay = text_editor->testAttribute(Qt::WA_NativeWindow) &&
        text_editor->cursorWidth() == 2 &&
        (!editor_.session.text_edit() || (text_editor->isVisible() && text_editor->hasFocus()));
    const bool icons = !header_->new_button()->icon().isNull() && !header_->open_button()->icon().isNull() &&
        !header_->save_button()->icon().isNull() && !header_->undo_button()->icon().isNull() && !header_->redo_button()->icon().isNull();
    const bool passed = anchor && handles && scale_handle && rotate_handle && oriented_box &&
        rotated_resize && opposite_anchor && free_corner && alt_center && shift_proportion &&
        movable_pivot && resize_keeps_pivot && rotate_uses_pivot && pivot_escape &&
        handle_cursors && text_overlay && icons;
    if (!passed) {
      std::fprintf(stderr, "transform smoke failed: anchor=%d bounded=%d handles=%d/%d scale=%d rotate=%d oriented=%d rotated_resize=%d opposite=%d free_corner=%d alt_center=%d shift=%d pivot=%d keep_pivot=%d pivot_rotate=%d pivot_escape=%d cursors=%d text=%d icons=%d\n",
                   anchor, frame_bounded, visible_handles, handles, scale_handle, rotate_handle,
                   oriented_box, rotated_resize, opposite_anchor, free_corner, alt_center,
                   shift_proportion, movable_pivot, resize_keeps_pivot, rotate_uses_pivot,
                   pivot_escape, handle_cursors, text_overlay, icons);
    }
    return passed;
  }

  bool exercise_latest_ui_contract();
  bool exercise_transformed_artboard_click() {
    if (!slice001_smoke_ || editor_.session.document().artboards().empty()) return true;
    const auto& board = editor_.session.document().artboards().back();
    const auto world = vecto::core::transform_point(vecto::core::affine_from(board.transform), {24.0, 24.0});
    // Project through the canvas's own camera: the view is not guaranteed to be the fitted default.
    const auto projection = vecto::core::make_canvas_projection(
        editor_.frame.scene().artboard_bounds, canvas_->width(), canvas_->height(),
        canvas_->devicePixelRatioF(), canvas_->project_view().camera);
    const auto view = projection.world_to_view(world);
    const QPointF point(view.x, view.y);
    const bool inside_canvas = canvas_->rect().contains(point.toPoint());
    QMouseEvent press(QEvent::MouseButtonPress, point, canvas_->mapToGlobal(point.toPoint()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, point, canvas_->mapToGlobal(point.toPoint()),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &release);
    QApplication::processEvents();
    const bool selection_cleared = !editor_.session.selection().primary;
    const bool board_active = editor_.session.active_artboard_id() == board.id;
    // A narrow window (--reduced-viewport) forces the right dock into its
    // collapsed strip, which hides Attributes; the click still records the
    // Attributes panel as active for when the dock opens.
    const auto workspace_layout =
        vecto::application::evaluate_layout(width(), height(), workspace_);
    const bool dock_collapsed =
        workspace_layout.forced_right_collapse || workspace_.right_dock_collapsed;
    const bool attributes_active = workspace_.active_panel == vecto::application::Panel::attributes;
    const bool attributes_shown = attributes_active &&
        (dock_collapsed || attributes_panel_->isVisible());
    const bool artboard_controls = dock_collapsed ||
        attributes_panel_->artboard_controls()->isVisible();
    const bool passed = inside_canvas && selection_cleared && board_active && attributes_shown &&
        artboard_controls;
    if (!passed) {
      std::fprintf(stderr,
          "transformed artboard click smoke failed: point=%.1f,%.1f canvas=%dx%d inside=%d "
          "selection_cleared=%d board_active=%d attributes=%d panel=%d dock_collapsed=%d "
          "attributes_visible=%d artboard_controls=%d\n",
          point.x(), point.y(), canvas_->width(), canvas_->height(), inside_canvas,
          selection_cleared, board_active, attributes_shown, static_cast<int>(workspace_.active_panel),
          dock_collapsed, attributes_panel_->isVisible(),
          attributes_panel_->artboard_controls()->isVisible());
    }
    return passed;
  }

  bool exercise_collective_canvas_drag() {
    if (!slice001_smoke_ || editor_.session.document().primitives().size() < 2) return true;
    const auto first = editor_.session.document().primitives()[0].id;
    const auto second = editor_.session.document().primitives()[1].id;
    if (!editor_.session.set_selection({first, second}, second).ok) return false;
    canvas_->submit_scene(); sync_panels();
    const auto item = std::ranges::find(editor_.frame.scene().items, second,
                                        &vecto::core::DrawItem::owner);
    const auto before_first = editor_.session.document().world_matrix(first);
    const auto before_second = editor_.session.document().world_matrix(second);
    if (item == editor_.frame.scene().items.end() || !before_first || !before_second) return false;
    const auto projection = vecto::core::make_canvas_projection(
        editor_.frame.scene().artboard_bounds, canvas_->width(), canvas_->height(),
        canvas_->devicePixelRatioF(), {});
    const vecto::core::Point center{item->transformed_bounds.x + item->transformed_bounds.width / 2.0,
                                    item->transformed_bounds.y + item->transformed_bounds.height / 2.0};
    const auto view = projection.world_to_view(center);
    const QPointF press_point(view.x, view.y), final_point = press_point + QPointF(31.0, 19.0);
    const auto final_world = projection.view_to_world({final_point.x(), final_point.y()});
    const vecto::core::Point expected{final_world.x - center.x, final_world.y - center.y};
    const auto history = editor_.session.undo_size();
    // The drag checks an exact collective delta. Snap distances are screen
    // pixels, so a smaller canvas (150% display scale) puts neighbouring
    // artboard edges in range and the move would snap onto them.
    const auto saved_snaps = canvas_->snap_preferences();
    auto snaps = saved_snaps;
    snaps.enabled = false;
    canvas_->set_snap_preferences(snaps);
    QMouseEvent press(QEvent::MouseButtonPress, press_point,
                      canvas_->mapToGlobal(press_point.toPoint()), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &press);
    const QPointF middle = (press_point + final_point) / 2.0;
    QMouseEvent move_one(QEvent::MouseMove, middle, canvas_->mapToGlobal(middle.toPoint()),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &move_one);
    QMouseEvent move_two(QEvent::MouseMove, final_point, canvas_->mapToGlobal(final_point.toPoint()),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &move_two);
    QMouseEvent release(QEvent::MouseButtonRelease, final_point,
                        canvas_->mapToGlobal(final_point.toPoint()), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &release); QApplication::processEvents();
    canvas_->set_snap_preferences(saved_snaps);
    const auto after_first = editor_.session.document().world_matrix(first);
    const auto after_second = editor_.session.document().world_matrix(second);
    auto delta = [](vecto::core::AffineTransform before, vecto::core::AffineTransform after) {
      const auto start = vecto::core::transform_point(before, {});
      const auto end = vecto::core::transform_point(after, {});
      return vecto::core::Point{end.x - start.x, end.y - start.y};
    };
    const auto first_delta = after_first ? delta(*before_first, *after_first) : vecto::core::Point{};
    const auto second_delta = after_second ? delta(*before_second, *after_second) : vecto::core::Point{};
    const bool passed = after_first && after_second && editor_.session.selection().ordered.size() == 2 &&
        editor_.session.selection().primary == second && editor_.session.undo_size() == history + 1 &&
        std::abs(first_delta.x - expected.x) < 1e-6 && std::abs(first_delta.y - expected.y) < 1e-6 &&
        std::abs(second_delta.x - expected.x) < 1e-6 && std::abs(second_delta.y - expected.y) < 1e-6;
    if (!passed) std::fprintf(stderr,
        "collective no-modifier canvas drag smoke failed: selected=%zu undo=%zu expected_undo=%zu "
        "first=%.6f,%.6f second=%.6f,%.6f expected=%.6f,%.6f dpr=%.2f\n",
        editor_.session.selection().ordered.size(), static_cast<std::size_t>(editor_.session.undo_size()),
        static_cast<std::size_t>(history + 1), first_delta.x, first_delta.y,
        second_delta.x, second_delta.y, expected.x, expected.y, canvas_->devicePixelRatioF());
    (void)editor_.session.undo(); canvas_->submit_scene(); sync_panels();
    return passed;
  }

  bool exercise_application_menu_contract();
  bool exercise_attribute_tabs_contract();
#include "slice011_effector_field_smoke.inc"

  bool exercise_slice010_cloner_contract() {
    if (!editor_.session.selection().primary) return false;
    const auto cloner_id = *editor_.session.selection().primary;
    const auto* cloner = editor_.session.document().find_generate_modifier(cloner_id);
    auto* tabs = attributes_panel_->tabs();
    auto* mode = findChild<QComboBox*>(QStringLiteral("ClonerDistribution"));
    const bool menu = findChild<QAction*>(QStringLiteral("CreateCloner")) != nullptr &&
        findChild<QMenu*>(QStringLiteral("CreateGeneratorsMenu")) != nullptr;
    auto* cloner_controls = attributes_panel_->cloner_attributes();
    const bool cloner_kind = cloner && cloner->kind == vecto::core::GenerateModifierKind::cloner;
    // The Cloner pages are attribute tabs of their own, not a nested tab bar.
    const bool cloner_tabs = tabs->indexOf(cloner_controls->sources_page()) >= 0 &&
        tabs->indexOf(cloner_controls->display_page()) >= 0 &&
        tabs->tabText(tabs->indexOf(cloner_controls->child_transforms_page())) ==
            QStringLiteral("Child Transforms") &&
        cloner_controls->findChildren<QTabBar*>().empty();
    // Distribution modes: Grid, Radial, Path, Point Cloud
    // (cloner_property_presentation.cpp).
    const int mode_count = mode ? mode->count() : -1;
    const QString mode_value = mode ? mode->currentData().toString() : QString();
    const bool distribution_mode = mode_count == 4 && mode_value == QStringLiteral("grid");
    const bool cloner_rows =
        findChild<QComboBox*>(QStringLiteral("ClonerEnum_cloner.source.mode")) &&
        findChild<QComboBox*>(QStringLiteral("ClonerEnum_cloner.appearance.viewport")) &&
        findChild<QWidget*>(QStringLiteral("ClonerScrub_cloner.transform.position.x"));
    const bool attributes = cloner_kind && cloner_tabs && distribution_mode && cloner_rows;
    if (!attributes) {
      std::fprintf(stderr,
          "Slice 010 Cloner attributes: kind=%d tabs=%d mode_count=%d mode=%s rows=%d\n",
          cloner_kind, cloner_tabs, mode_count, qPrintable(mode_value), cloner_rows);
    }
    bool source_marker{};
    std::function<void(const QModelIndex&)> inspect = [&](const QModelIndex& item) {
      source_marker |= item.data().toString().contains(QStringLiteral("source"));
      for (int index = 0; index < object_manager_->tree()->model()->rowCount(item); ++index)
        inspect(object_manager_->tree()->model()->index(index, 0, item));
    };
    inspect({});
    editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::parameter_widgets);
    sync_panels();
    QCoreApplication::processEvents();
    auto* distribution_form = findChild<QFormLayout*>(
        QStringLiteral("ClonerDistributionForm"));
    const bool expanded_top_aligned = distribution_form &&
        attributes_panel_->cloner_attributes()->height()>180 && distribution_form->formAlignment().testFlag(Qt::AlignTop);
    int visible_parameters{};
    for (int index = 0; index < 4; ++index) {
      auto* field = canvas_->findChild<QDoubleSpinBox*>(
          QStringLiteral("canvasParameter%1").arg(index));
      visible_parameters += field && field->isVisible() ? 1 : 0;
    }
    mode = findChild<QComboBox*>(QStringLiteral("ClonerDistribution"));
    const int radial = mode ? mode->findData(QStringLiteral("radial")) : -1;
    if (mode && radial >= 0) {
      mode->setCurrentIndex(radial);
      QMetaObject::invokeMethod(mode, "activated", Qt::DirectConnection, Q_ARG(int, radial));
      sync_panels();
    }
    cloner = editor_.session.document().find_generate_modifier(cloner_id);
    const bool switched = cloner &&
        cloner->cloner_distribution == vecto::core::ClonerDistribution::radial;
    const bool passed = menu && attributes && source_marker && expanded_top_aligned &&
        visible_parameters == 0 && switched;
    if (!passed) std::fprintf(stderr,
        "Slice 010 Cloner smoke failed: menu=%d attributes=%d source=%d top_aligned=%d "
        "height=%d fields=%d radial=%d\n",
        menu, attributes, source_marker, expanded_top_aligned,
        attributes_panel_->cloner_attributes()->height(), visible_parameters, switched);
    return passed;
  }

  void finish_smoke() {
    // The slice005 appearance smoke re-posts this call when it completes.
    if (defer_finish_for_slice005_smoke()) return;
    if (slice011_smoke_) {
      const bool passed = exercise_slice011_effector_field_contract();
      qInfo("VECTO_SLICE011_SMOKE effectors=%llu fields=%llu result=%s",
            static_cast<unsigned long long>(editor_.session.document().effectors().size()),
            static_cast<unsigned long long>(editor_.session.document().fields().size()),
            passed ? "pass" : "fail");
      QApplication::exit(passed ? 0 : 2); return;
    }
    if (slice010_smoke_) {
      const bool passed = exercise_slice010_cloner_contract();
      const auto metrics = canvas_->metrics();
      qInfo("VECTO_SLICE010_SMOKE instances=%llu batches=%llu result=%s",
            static_cast<unsigned long long>(metrics.instance_records),
            static_cast<unsigned long long>(metrics.instance_batches),
            passed ? "pass" : "fail");
      QApplication::exit(passed ? 0 : 2);
      return;
    }
    if (attribute_tabs_smoke_) {
      const bool passed = exercise_attribute_tabs_contract();
      qInfo("VECTO_ATTRIBUTE_TABS result=%s", passed ? "pass" : "fail");
      QApplication::exit(passed ? 0 : 2);
      return;
    }
    if (primitive001_smoke_) {
      const auto renderer = canvas_->metrics();
      const bool passed = primitive_contract_passed_ && renderer.frames_presented > 0 &&
          renderer.gpu_submissions > 0;
      qInfo("VECTO_PRIMITIVE001_SMOKE schema=6 primitives=%zu draw_items=%zu result=%s",
            editor_.session.document().primitives().size(), editor_.frame.scene().items.size(),
            passed ? "pass" : "fail");
      QApplication::exit(passed ? 0 : 2);
      return;
    }
    const bool reduced = QApplication::arguments().contains(QStringLiteral("--reduced-viewport"));
    const bool application_menu_passed = exercise_application_menu_contract();
    const bool rows_passed = !slice001_smoke_ || reduced || exercise_artboard_rows(true);
    const bool lifecycle_passed = !slice001_smoke_ || exercise_lifecycle_controls();
    const bool slice002_widget_passed = exercise_slice002_rich_text_widget_edit();
    const bool slice002_font_passed = exercise_slice002_portable_font_styles();
    const bool slice002_area_passed = exercise_slice002_area_text_canvas_drag();
    const bool slice003_handle_passed = exercise_slice003_bend_handle();
    const bool slice004_nested_handle_passed = exercise_slice004_nested_operand_handle();
    const bool transform_overlay_passed = slice003_smoke_ || slice004_smoke_ ||
        exercise_transform_overlay_and_drag_anchor();
    const bool latest_ui_passed = slice003_smoke_ || slice004_smoke_ ||
        exercise_latest_ui_contract();
    const bool collective_drag_passed = slice003_smoke_ || slice004_smoke_ ||
        exercise_collective_canvas_drag();
    const bool artboard_click_passed = exercise_transformed_artboard_click();
    // The live evidence reads desktop pixels. Windows can place the harness
    // window partly past its screen's edge, which clips the captured canvas.
    if (const auto* window_screen = screen()) {
      const QRect available = window_screen->availableGeometry();
      if (!available.contains(frameGeometry())) move(available.topLeft());
    }
    const auto live_ui = (!slice001_smoke_ && !slice002_smoke_ && !slice003_smoke_ &&
                          !slice004_smoke_ && !slice006_smoke_)
        ? run_live_ui_evidence(*canvas_, editor_)
        : LiveUiEvidence{true, true, true, true, true, true, true, true};
    if (!live_ui.passed()) std::fprintf(stderr,
        "live UI evidence failed: outline=%d handles=%d real_handle=%d caret=%d ctrl_a=%d area=%d "
        "dpr=%.2f canvas_origin=%d,%d\n",
        live_ui.selection_outline, live_ui.ten_handles, live_ui.real_handle_hit,
        live_ui.text_caret, live_ui.control_a_highlight, live_ui.area_text_frame,
        canvas_->devicePixelRatioF(), canvas_->mapToGlobal(QPoint()).x(),
        canvas_->mapToGlobal(QPoint()).y());
    const auto renderer = canvas_->metrics();
    const bool expect_attributes =
        QApplication::arguments().contains(QStringLiteral("--expect-attributes-tab"));
    const bool restored_tab = !expect_attributes ||
        (!workspace_.object_manager_tab_active &&
          workspace_.active_panel == vecto::application::Panel::attributes &&
          attributes_panel_->isVisible() && object_manager_->isVisible());
    int artboard_row_count{};
    for (int index = 0; index < object_manager_->tree()->model()->rowCount(); ++index) {
      const auto item = object_manager_->tree()->model()->index(index, 0);
      if (item.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard")) {
        ++artboard_row_count;
      }
    }
    const auto active_markers = std::count_if(
        editor_.frame.scene().artboards.begin(), editor_.frame.scene().artboards.end(),
        [](const auto& board) { return board.active; });
    const bool slice001_passed = !slice001_smoke_ ||
        (editor_.session.document().artboards().size() == 32 &&
         editor_.session.document().primitives().size() == 32 && object_manager_->tree()->model()->rowCount() == 32 &&
         editor_.frame.scene().artboards.size() == 32 &&
         editor_.frame.scene().items.size() == 32 &&
         active_markers == 1 &&
          artboard_row_count == 32 && rows_passed && lifecycle_passed &&
          findChild<QWidget*>(QStringLiteral("CreateArtboard")) == nullptr &&
          findChild<QWidget*>(QStringLiteral("ApplyArtboardSize")) == nullptr &&
          findChild<QWidget*>(QStringLiteral("DeleteArtboard")) == nullptr);
    if (!slice001_passed) {
      std::fprintf(stderr,
          "slice001 conditions: artboards=%zu primitives=%zu tree_rows=%d scene_artboards=%zu "
          "scene_items=%zu (all expected 32) active_markers=%d expected=1 artboard_rows=%d "
          "expected=32 rows=%d reduced=%d lifecycle=%d legacy_create=%d legacy_apply=%d "
          "legacy_delete=%d (legacy expected 0)\n",
          editor_.session.document().artboards().size(),
          editor_.session.document().primitives().size(),
          object_manager_->tree()->model()->rowCount(), editor_.frame.scene().artboards.size(),
          editor_.frame.scene().items.size(), static_cast<int>(active_markers),
          artboard_row_count, rows_passed, reduced, lifecycle_passed,
          findChild<QWidget*>(QStringLiteral("CreateArtboard")) != nullptr,
          findChild<QWidget*>(QStringLiteral("ApplyArtboardSize")) != nullptr,
          findChild<QWidget*>(QStringLiteral("DeleteArtboard")) != nullptr);
    }
    const bool slice002_passed = !slice002_smoke_ ||
        (editor_.session.document().texts().size() == 1 && editor_.session.document().texts().front().content.find("office") == 0 &&
         editor_.frame.scene().items.size() == 1 &&
         editor_.frame.scene().items.front().text_layout &&
         editor_.frame.scene().items.front().owner == editor_.session.document().texts().front().id &&
         findChild<QWidget*>(QStringLiteral("TextTool")) &&
          findChild<QWidget*>(QStringLiteral("fontSearch")) && slice002_widget_passed &&
            slice002_font_passed && slice002_area_passed);
    if (!slice002_passed) {
      const auto& texts = editor_.session.document().texts();
      const auto& items = editor_.frame.scene().items;
      std::fprintf(stderr,
          "slice002 conditions: texts=%zu expected=1 office_prefix=%d scene_items=%zu expected=1 "
          "text_layout=%d owner_matches=%d text_tool=%d font_search=%d widget=%d fonts=%d "
          "area=%d\n",
          texts.size(), !texts.empty() && texts.front().content.find("office") == 0,
          items.size(), !items.empty() && static_cast<bool>(items.front().text_layout),
          !items.empty() && !texts.empty() && items.front().owner == texts.front().id,
          findChild<QWidget*>(QStringLiteral("TextTool")) != nullptr,
          findChild<QWidget*>(QStringLiteral("fontSearch")) != nullptr,
          slice002_widget_passed, slice002_font_passed, slice002_area_passed);
    }
    const auto bend_mapping_present = [&] {
      if (!slice003_smoke_ || editor_.session.document().bends().empty() ||
          editor_.frame.scene().items.empty()) return !slice003_smoke_;
      const auto bend = editor_.session.document().bends().front().id;
      return std::ranges::find(editor_.frame.scene().items.front().modifier_mappings,
          bend, &vecto::core::ModifierMapping::modifier) !=
          editor_.frame.scene().items.front().modifier_mappings.end();
    }();
    const bool bend_attributes_do_not_overlap_tabs =
        attributes_panel_->tabs()->currentWidget() == attributes_panel_->object_attributes() && attributes_panel_->bend_attributes()->isVisible();
    const bool slice003_passed = !slice003_smoke_ ||
        (editor_.session.document().bends().size() == 1 &&
         editor_.session.document().primitives().size() == 1 &&
         editor_.frame.scene().items.size() == 1 && bend_mapping_present &&
          editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::parameter_widgets &&
          canvas_->bend_strength_handle_geometry().has_value() && attributes_panel_->bend_attributes()->isVisible() &&
          bend_attributes_do_not_overlap_tabs &&
          findChild<QWidget*>(QStringLiteral("bendMode")) != nullptr &&
          findChild<QWidget*>(QStringLiteral("bend.width")) != nullptr &&
          findChild<QWidget*>(QStringLiteral("bend.height")) != nullptr &&
          findChild<QWidget*>(QStringLiteral("transform.rotation")) != nullptr &&
           findChild<QAction*>(QStringLiteral("CreateBend")) != nullptr);
    const bool slice004_passed = !slice004_smoke_ ||
        (editor_.session.document().booleans().size() == 2 &&
         editor_.session.document().primitives().size() == 3 &&
         editor_.frame.scene().items.size() == 1 &&
         editor_.frame.scene().items.front().owner == editor_.session.document().booleans().back().id &&
         !editor_.frame.scene().items.front().appearance_layers.empty() &&
         attributes_panel_->boolean_attributes()->isVisible() &&
         findChild<QWidget*>(QStringLiteral("booleanMode")) != nullptr &&
         findChild<QAction*>(QStringLiteral("CreateBoolean")) != nullptr);
    const bool passed = (slice001_smoke_ || slice002_smoke_ || slice003_smoke_ || slice004_smoke_ || editor_.session.document().primitives().size() == 1) &&
        (slice001_smoke_ || editor_.frame.scene().items.size() == 1) && slice001_passed && slice002_passed &&
        slice003_passed && slice004_passed &&
        (!slice005_smoke_ || slice005_contract_passed_) &&
        (!slice006_smoke_ || slice006_contract_passed_) && slice003_handle_passed &&
        slice004_nested_handle_passed &&
        renderer.frames_presented > 0 && renderer.gpu_submissions > 0 && restored_tab &&
         field_contract_passed_ && lifecycle_contract_passed_ && application_menu_passed &&
         transform_overlay_passed && latest_ui_passed && collective_drag_passed && artboard_click_passed &&
         live_ui.passed() &&
        (!slice001_smoke_ || !editor_.session.selection().primary ||
         canvas_->projection_alignment_valid());
    if (!passed) {
      const bool item_counts = (slice001_smoke_ || slice002_smoke_ || slice003_smoke_ ||
                                slice004_smoke_ || editor_.session.document().primitives().size() == 1) &&
          (slice001_smoke_ || editor_.frame.scene().items.size() == 1);
      const bool projection_aligned = !slice001_smoke_ || !editor_.session.selection().primary ||
          canvas_->projection_alignment_valid();
      std::fprintf(stderr,
          "smoke conditions: counts=%d slice001=%d slice002=%d slice003=%d slice004=%d "
          "slice005=%d slice006=%d slice003_handle=%d slice004_nested=%d frames=%d restored_tab=%d "
          "field=%d lifecycle=%d application_menu=%d transform=%d latest_ui=%d collective_drag=%d "
          "artboard_click=%d live_ui=%d projection=%d\n",
          item_counts, slice001_passed, slice002_passed, slice003_passed, slice004_passed,
          !slice005_smoke_ || slice005_contract_passed_, !slice006_smoke_ || slice006_contract_passed_,
          slice003_handle_passed, slice004_nested_handle_passed,
          renderer.frames_presented > 0 && renderer.gpu_submissions > 0, restored_tab,
          field_contract_passed_, lifecycle_contract_passed_, application_menu_passed,
          transform_overlay_passed, latest_ui_passed, collective_drag_passed, artboard_click_passed,
          live_ui.passed(), projection_aligned);
      if (!restored_tab) {
        std::fprintf(stderr,
            "restored attributes tab: object_manager_tab_active=%d panel=%d attributes_visible=%d "
            "objects_visible=%d\n",
            workspace_.object_manager_tab_active, static_cast<int>(workspace_.active_panel),
            attributes_panel_->isVisible(), object_manager_->isVisible());
      }
      if (!slice004_passed) {
        const auto& items = editor_.frame.scene().items;
        std::fprintf(stderr,
            "slice004 result: booleans=%zu primitives=%zu items=%zu owner_is_outer=%d "
            "appearance_layers=%zu boolean_attributes_visible=%d booleanMode=%d CreateBoolean=%d\n",
            editor_.session.document().booleans().size(),
            editor_.session.document().primitives().size(), items.size(),
            !items.empty() && !editor_.session.document().booleans().empty() &&
                items.front().owner == editor_.session.document().booleans().back().id,
            items.empty() ? std::size_t{0} : items.front().appearance_layers.size(),
            attributes_panel_->boolean_attributes()->isVisible(),
            findChild<QWidget*>(QStringLiteral("booleanMode")) != nullptr,
            findChild<QAction*>(QStringLiteral("CreateBoolean")) != nullptr);
      }
    }
    qInfo("VECTO_%s_SMOKE schema=1 artboards=%zu rectangles=%zu draw_items=%zu "
          "viewport=%dx%d frames=%llu submissions=%llu result=%s",
            slice006_smoke_ ? "SLICE006" : slice005_smoke_ ? "SLICE005" :
               slice004_smoke_ ? "SLICE004" :
               slice003_smoke_ ? "SLICE003" : slice002_smoke_ ? "SLICE002" :
               slice001_smoke_ ? "SLICE001_A" : "SLICE000",
          editor_.session.document().artboards().size(), editor_.session.document().primitives().size(),
          editor_.frame.scene().items.size(), width(), height(),
          static_cast<unsigned long long>(renderer.frames_presented),
           static_cast<unsigned long long>(renderer.gpu_submissions), passed ? "pass" : "fail");
    qInfo("VECTO_LIVE_UI outline=%d handles=%d real_handle=%d caret=%d ctrl_a=%d area=%d captures=%s;%s;%s",
           live_ui.selection_outline, live_ui.ten_handles, live_ui.real_handle_hit,
           live_ui.text_caret, live_ui.control_a_highlight, live_ui.area_text_frame,
          qPrintable(live_ui.overlay_capture), qPrintable(live_ui.caret_capture),
          qPrintable(live_ui.selection_capture));
    QApplication::exit(passed ? 0 : 2);
  }
  void setup_slice003_smoke() {
    (void)editor_.creation.create_rectangle();
    const auto source = editor_.session.selection().primary;
    auto* create_bend = findChild<QAction*>(QStringLiteral("CreateBend"));
    require_lifecycle(create_bend != nullptr, "slice003 CreateBend action");
    if (create_bend) create_bend->trigger();
    const auto bend = editor_.session.selection().primary;
    require_lifecycle(source && bend && editor_.session.document().find_bend(*bend) &&
                          editor_.session.document().parent_of(*source) == *bend,
                      "slice003 Bend wraps the rectangle");
    (void)editor_.properties.set_properties({
        {std::string(vecto::core::kBendStrength), 135.0},
        {std::string(vecto::core::kBendStart), 0.15},
        {std::string(vecto::core::kBendEnd), 0.85}}, "Slice 003 smoke Bend");
  }

  void setup_slice004_smoke() {
    (void)editor_.creation.create_rectangle();
    const auto first = editor_.session.selection().primary;
    (void)editor_.properties.set_properties({{std::string(vecto::core::kTransformPositionX), 880.0}});
    (void)editor_.creation.create_rectangle();
    const auto second = editor_.session.selection().primary;
    (void)editor_.properties.set_properties({{std::string(vecto::core::kTransformPositionX), 1040.0}});
    if (first && second) (void)editor_.session.set_selection({*first, *second}, *first);
    sync_panels();
    // The quick actions live in the Booleans dropdown (ContextToolbar); opening
    // it refreshes their availability from the selection.
    auto* quick_actions = context_->boolean_quick_actions();
    if (quick_actions) quick_actions->refresh();
    auto* unite = findChild<QPushButton*>(QStringLiteral("BooleanQuickUnite"));
    auto* exclude = findChild<QPushButton*>(QStringLiteral("BooleanQuickExclude"));
    auto* compound = findChild<QPushButton*>(QStringLiteral("BooleanQuickCompound"));
    // The Boolean page is built lazily on first access; build it before the lookup.
    auto* boolean_page = attributes_panel_->boolean_attributes();
    auto* winding = boolean_page
        ? boolean_page->findChild<QComboBox*>(QStringLiteral("booleanWindingRule"))
        : nullptr;
    require_lifecycle(quick_actions && !quick_actions->isHidden(),
                      "slice004 Boolean quick actions available for two shapes");
    require_lifecycle(unite && findChild<QPushButton*>(QStringLiteral("BooleanQuickSubtract")) &&
                          findChild<QPushButton*>(QStringLiteral("BooleanQuickIntersect")) &&
                          exclude && compound,
                      "slice004 Boolean quick action buttons");
    require_lifecycle(winding != nullptr, "slice004 booleanWindingRule control");
    const auto selected_boolean_mode = [this]() -> std::optional<vecto::core::BooleanMode> {
      const auto primary = editor_.session.selection().primary;
      const auto* boolean = primary ? editor_.session.document().find_boolean(*primary) : nullptr;
      return boolean ? std::optional{boolean->mode} : std::nullopt;
    };
    if (exclude) {
      const auto intent_before_preview =
          vecto::core::DocumentCodec::encode(editor_.session.document());
      send_pointer_enter(exclude);
      require_lifecycle(editor_.session.transaction_active() &&
                            selected_boolean_mode() == vecto::core::BooleanMode::xor_,
                        "slice004 Exclude hover previews an Exclude Boolean");
      QEvent leave(QEvent::Leave);
      QApplication::sendEvent(exclude, &leave);
      require_lifecycle(!editor_.session.transaction_active() &&
                            vecto::core::DocumentCodec::encode(editor_.session.document()) ==
                                intent_before_preview,
                        "slice004 leaving Exclude restores the document");
    }
    if (compound && winding) {
      send_pointer_enter(compound);
      attributes_panel_->boolean_attributes()->refresh();
      require_lifecycle(!winding->isHidden() && winding->count() == 2 &&
                            winding->currentData().toString() == QStringLiteral("non-zero"),
                        "slice004 Compound hover shows Non-Zero winding");
      QEvent leave(QEvent::Leave);
      QApplication::sendEvent(compound, &leave);
    }
    if (unite) {
      send_pointer_enter(unite);
      unite->click();
      require_lifecycle(!editor_.session.transaction_active() &&
                            selected_boolean_mode() == vecto::core::BooleanMode::union_,
                        "slice004 Unite click commits a Union Boolean");
      attributes_panel_->boolean_attributes()->refresh();
      require_lifecycle(winding && winding->isHidden(), "slice004 Union hides winding");
    }
    const auto inner = editor_.session.selection().primary;
    require_lifecycle(editor_.properties.set_properties({
        {std::string(vecto::core::kTransformRotation), 13.0},
        {std::string(vecto::core::kTransformScaleX), 1.08},
        {std::string(vecto::core::kTransformScaleY), 0.92}},
        "Slice 004 nested inner transform").ok, "slice004 inner Boolean transform");
    (void)editor_.creation.create_rectangle();
    const auto third = editor_.session.selection().primary;
    (void)editor_.properties.set_properties({{std::string(vecto::core::kTransformPositionX), 1180.0}});
    if (inner && third) (void)editor_.session.set_selection({*inner, *third}, *inner);
    require_lifecycle(editor_.creation.create_boolean(vecto::core::CreationMode::parent).ok,
                      "slice004 outer Boolean created");
    require_lifecycle(editor_.properties.set_properties({
        {std::string(vecto::core::kBooleanMode), std::string("difference")},
        {std::string(vecto::core::kTransformRotation), -9.0},
        {std::string(vecto::core::kTransformScaleX), 0.95},
        {std::string(vecto::core::kTransformScaleY), 1.05}},
        "Slice 004 smoke mode").ok, "slice004 outer Boolean mode and transform");
  }

  // Ands one setup step into the lifecycle contract and names it when it fails.
  void require_lifecycle(bool ok, const char* reason) {
    if (!ok) std::fprintf(stderr, "lifecycle contract failed: %s\n", reason);
    lifecycle_contract_passed_ &= ok;
  }

  // A hover the product accepts: the Enter replays the pointer's current
  // position, so tablet parked-pointer filtering does not reject it, and it is a
  // real QEnterEvent for filters that read its position.
  static void send_pointer_enter(QWidget* widget) {
    const QPointF global = vecto::ui::TabletInput::cursor_position();
    const QPointF local = widget->mapFromGlobal(global);
    QEnterEvent enter(local, local, global);
    QApplication::sendEvent(widget, &enter);
  }

  bool exercise_slice004_nested_operand_handle() {
    if (!slice004_smoke_ || editor_.session.document().booleans().size() != 2 ||
        editor_.session.document().primitives().size() != 3) return !slice004_smoke_;
    const auto deepest = editor_.session.document().primitives().front().id;
    const auto inner = editor_.session.document().booleans().front().id;
    const auto outer = editor_.session.document().booleans().back().id;
    const auto inner_before = editor_.session.document().find_boolean(inner)->transform;
    const auto outer_before = editor_.session.document().find_boolean(outer)->transform;
    if (!editor_.session.set_selection(deepest).ok) return false;
    for (int attempt = 0; attempt < 2 &&
         editor_.tools.widget_mode() != vecto::core::CanvasWidgetMode::transform_box; ++attempt) {
      (void)editor_.tools.activate_or_toggle_move_select();
    }
    canvas_->submit_scene(); canvas_->update_overlays(); QApplication::processEvents();
    const auto* rectangle = editor_.session.document().find_primitive(deepest);
    const auto deepest_world = editor_.session.document().world_matrix(deepest);
    if (!rectangle || !deepest_world) return false;
    // Use the canvas's own view: earlier smokes in the same run (slice005) can
    // leave it zoomed or panned, so a default-view projection maps elsewhere.
    const auto projection = vecto::core::make_canvas_projection(
        editor_.frame.scene().artboard_bounds, canvas_->width(), canvas_->height(),
        canvas_->devicePixelRatioF(), canvas_->project_view().camera);
    const std::array<vecto::core::Point, 4> local{{
        {0.0, 0.0}, {rectangle->width, 0.0},
        {rectangle->width, rectangle->height}, {0.0, rectangle->height}}};
    const auto quad = canvas_->selection_overlay().selection_quad();
    const auto& generated = editor_.frame.scene().items.front();
    const auto source_layer = std::ranges::find(
        generated.appearance_layers, deepest,
        &vecto::core::EvaluatedAppearanceLayer::source);
    bool world_aligned = false;
    if (source_layer != generated.appearance_layers.end()) {
      const auto layer_world = vecto::core::compose(
          generated.world_matrix, source_layer->replay_transform);
      world_aligned = std::abs(layer_world.a - deepest_world->a) < 1.0e-9 &&
          std::abs(layer_world.b - deepest_world->b) < 1.0e-9 &&
          std::abs(layer_world.c - deepest_world->c) < 1.0e-9 &&
          std::abs(layer_world.d - deepest_world->d) < 1.0e-9 &&
          std::abs(layer_world.tx - deepest_world->tx) < 1.0e-9 &&
          std::abs(layer_world.ty - deepest_world->ty) < 1.0e-9;
    }
    const auto first_world = vecto::core::transform_point(*deepest_world, local.front());
    const auto first_view = projection.world_to_view(first_world);
    for (std::size_t index = 0; index < local.size(); ++index) {
      const auto expected_world = vecto::core::transform_point(*deepest_world, local[index]);
      const auto expected_view = projection.world_to_view(expected_world);
      const auto error = std::hypot(
          (quad[index].x() - quad.front().x()) - (expected_view.x - first_view.x),
          (quad[index].y() - quad.front().y()) - (expected_view.y - first_view.y));
      world_aligned &= error <= 2.0;
    }
    int visible_handles{};
    for (std::size_t index = 0; index < 10; ++index)
      visible_handles += canvas_->transform_handle_geometry(index).has_value() ? 1 : 0;
    const auto child_before = *editor_.session.document().transform_of(deepest);
    bool transformed{};
    bool rotation_target{};
    double expected_rotation_value = child_before.rotation;
    double actual_rotation_value = child_before.rotation;
    double target_angular_error = 1.0;
    if (const auto rotate = canvas_->transform_handle_geometry(8)) {
      const QPointF start = rotate->center();
      // The drag turns about the authored origin. The selection rectangle's centre
      // is rounded to whole logical pixels, which at fractional scales (150%) sits
      // over a pixel off and skews the expected angle by about 0.4 degrees.
      const auto origin_view = projection.world_to_view(
          vecto::core::transform_point(*deepest_world, child_before.origin));
      const QPointF pivot(origin_view.x, origin_view.y);
      QPointF vector = start - pivot;
      const double radians = 24.0 * std::numbers::pi / 180.0;
      const QPointF turned(vector.x() * std::cos(radians) - vector.y() * std::sin(radians),
                           vector.x() * std::sin(radians) + vector.y() * std::cos(radians));
      const QPointF finish = pivot + turned;
      const auto parent_world = editor_.session.document().world_matrix(inner);
      const auto parent_inverse = parent_world ? vecto::core::inverse(*parent_world) : std::nullopt;
      const auto start_world = projection.view_to_world({start.x(), start.y()});
      const auto pivot_world = projection.view_to_world({pivot.x(), pivot.y()});
      const auto finish_world = projection.view_to_world({finish.x(), finish.y()});
      double expected_rotation = child_before.rotation;
      if (parent_inverse) {
        const auto start_parent = vecto::core::transform_point(*parent_inverse, start_world);
        const auto pivot_parent = vecto::core::transform_point(*parent_inverse, pivot_world);
        const auto finish_parent = vecto::core::transform_point(*parent_inverse, finish_world);
        const double start_angle = std::atan2(
            start_parent.y - pivot_parent.y, start_parent.x - pivot_parent.x);
        const double finish_angle = std::atan2(
            finish_parent.y - pivot_parent.y, finish_parent.x - pivot_parent.x);
        expected_rotation += std::remainder(
            finish_angle - start_angle, 2.0 * std::numbers::pi) *
            180.0 / std::numbers::pi;
      }
      expected_rotation_value = expected_rotation;
      QMouseEvent press(QEvent::MouseButtonPress, start, canvas_->mapToGlobal(start.toPoint()),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &press);
      QMouseEvent move(QEvent::MouseMove, finish, canvas_->mapToGlobal(finish.toPoint()),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &move);
      QMouseEvent release(QEvent::MouseButtonRelease, finish,
                          canvas_->mapToGlobal(finish.toPoint()), Qt::LeftButton,
                          Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &release); QApplication::processEvents();
      const auto* child_after = editor_.session.document().transform_of(deepest);
      if (const auto rotated_handle = canvas_->transform_handle_geometry(8)) {
        const QPointF rotated_pivot = canvas_->selection_overlay().selection_geometry().center();
        const QPointF actual = rotated_handle->center() - rotated_pivot;
        const QPointF target = finish - pivot;
        const double denominator = std::hypot(actual.x(), actual.y()) *
            std::hypot(target.x(), target.y());
        target_angular_error = denominator > 0.0
            ? std::abs(actual.x() * target.y() - actual.y() * target.x()) / denominator
            : 1.0;
        rotation_target = denominator > 0.0 && target_angular_error <= 0.02 &&
            actual.x() * target.x() + actual.y() * target.y() > 0.0;
      }
      if (child_after) actual_rotation_value = child_after->rotation;
      transformed = child_after && parent_inverse &&
          std::abs(child_after->rotation - expected_rotation) <= 0.25 &&
          editor_.session.document().parent_of(deepest) == inner &&
          editor_.session.document().find_boolean(inner)->transform == inner_before &&
          editor_.session.document().find_boolean(outer)->transform == outer_before &&
          editor_.frame.scene().items.size() == 1 &&
          editor_.frame.scene().items.front().owner == outer;
    }

    const auto nested_move = exercise_nested_boolean_operand_move(
        *canvas_, editor_, deepest, inner, outer);
    (void)editor_.session.clear_selection(); canvas_->update_overlays();
    const auto& owner_item = editor_.frame.scene().items.front();
    const vecto::core::Point owner_center{
        owner_item.transformed_bounds.x + owner_item.transformed_bounds.width * 0.5,
        owner_item.transformed_bounds.y + owner_item.transformed_bounds.height * 0.5};
    const auto owner_view = projection.world_to_view(owner_center);
    const QPointF click(owner_view.x, owner_view.y);
    QMouseEvent owner_press(QEvent::MouseButtonPress, click,
                            canvas_->mapToGlobal(click.toPoint()), Qt::LeftButton,
                            Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &owner_press);
    QMouseEvent owner_release(QEvent::MouseButtonRelease, click,
                              canvas_->mapToGlobal(click.toPoint()), Qt::LeftButton,
                              Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &owner_release); QApplication::processEvents();
    const auto hit_primary = editor_.session.selection().primary;
    const bool owner_hit = hit_primary == outer;
    if (!owner_hit) std::fprintf(stderr,
        "nested Boolean owner click: click=%.1f,%.1f canvas=%dx%d bounds=%.1f,%.1f %.1fx%.1f items=%zu "
        "selected=%d inner=%d deepest=%d artboard=%d\n",
        click.x(), click.y(), canvas_->width(), canvas_->height(),
        owner_item.transformed_bounds.x, owner_item.transformed_bounds.y,
        owner_item.transformed_bounds.width, owner_item.transformed_bounds.height,
        editor_.frame.scene().items.size(), hit_primary.has_value(),
        hit_primary == inner, hit_primary == deepest,
        hit_primary && editor_.session.document().find_artboard(*hit_primary) != nullptr);
    sync_panels();
    const bool passed = world_aligned && visible_handles == 10 && transformed &&
        rotation_target && nested_move.passed() && owner_hit;
    if (!passed) std::fprintf(stderr,
        "nested Boolean operand handle smoke failed: world=%d handles=%d transformed=%d target=%d moved=%d undo_redo=%d owner_hit=%d rotation=%.9f expected=%.9f angular=%.9f\n",
        world_aligned, visible_handles, transformed, rotation_target,
        nested_move.authoritative_child_moved, nested_move.undo_redo, owner_hit,
        actual_rotation_value, expected_rotation_value, target_angular_error);
    return passed;
  }

  bool exercise_slice003_bend_handle() {
    if (!slice003_smoke_ || !editor_.session.selection().primary ||
        !editor_.session.document().find_bend(*editor_.session.selection().primary) ||
        editor_.session.document().primitives().empty()) return !slice003_smoke_;
    canvas_->update_overlays();
    const auto geometry = canvas_->bend_strength_handle_geometry();
    if (!geometry) return false;
    const auto bend = *editor_.session.selection().primary;
    const auto source_before = editor_.session.document().primitives().front();
    const double strength_before = editor_.session.document().find_bend(bend)->strength;
    const auto history = editor_.session.undo_size();
    const QPointF start = geometry->center();
    const QPointF finish = start + QPointF(32.0, 0.0);
    QMouseEvent press(QEvent::MouseButtonPress, start, canvas_->mapToGlobal(start.toPoint()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &press);
    QMouseEvent move(QEvent::MouseMove, finish, canvas_->mapToGlobal(finish.toPoint()),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, finish,
                        canvas_->mapToGlobal(finish.toPoint()), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &release);
    QApplication::processEvents();
    const auto* dragged = editor_.session.document().find_bend(bend);
    bool passed = dragged && std::abs(dragged->strength - (strength_before + 24.0)) < 1.0e-6 &&
        editor_.session.undo_size() == history + 1 &&
        editor_.session.document().primitives().front() == source_before;
    passed &= editor_.session.undo().ok && editor_.session.document().find_bend(bend)->strength == strength_before;
    passed &= editor_.session.redo().ok;
    const double committed = editor_.session.document().find_bend(bend)->strength;
    canvas_->submit_scene(); sync_panels(); canvas_->update_overlays();
    const auto cancel_geometry = canvas_->bend_strength_handle_geometry();
    if (!cancel_geometry) return false;
    const QPointF cancel_start = cancel_geometry->center();
    const QPointF cancel_finish = cancel_start - QPointF(26.0, 0.0);
    QMouseEvent cancel_press(QEvent::MouseButtonPress, cancel_start,
        canvas_->mapToGlobal(cancel_start.toPoint()), Qt::LeftButton,
        Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &cancel_press);
    QMouseEvent cancel_move(QEvent::MouseMove, cancel_finish,
        canvas_->mapToGlobal(cancel_finish.toPoint()), Qt::NoButton,
        Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &cancel_move);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &escape);
    QApplication::processEvents();
    passed &= editor_.session.document().find_bend(bend)->strength == committed &&
        editor_.session.undo_size() == history + 1;

    // A source selected through Object Manager remains directly editable even
    // though the deformer owns the evaluated result presented on canvas.
    passed &= editor_.session.set_selection(source_before.id).ok;
    editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::transform_box);
    canvas_->submit_scene(); sync_panels(); canvas_->update_overlays();
    passed &= canvas_->selection_overlay().overlay_visible() &&
        canvas_->transform_handle_geometry(0).has_value();
    passed &= editor_.session.set_selection(bend).ok;
    editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::parameter_widgets);
    canvas_->submit_scene(); sync_panels(); canvas_->update_overlays();
    if (!passed) std::fprintf(stderr, "Slice 003 Bend handle or nested source overlay smoke failed\n");
    return passed;
  }
