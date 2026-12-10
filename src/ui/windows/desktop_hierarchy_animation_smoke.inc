  void run_hierarchy_animation_smoke() {
    using namespace vecto::core;
    bool passed = true;
    const auto check = [&](bool value, const char* label) {
      if (!value) { passed = false; std::fprintf(stderr, "HIER-001 desktop: %s\n", label); }
    };
    check(editor_.session.new_document().ok, "new scene");
    check(editor_.creation.create_rectangle().ok, "create source");
    check(editor_.properties.set_properties({{std::string(kTransformRotation), 32.0},
        {std::string(kTransformScaleX), 1.7}, {std::string(kTransformScaleY), 0.8}}).ok, "nontrivial input space");
    const auto child = *editor_.session.selection().primary;
    check(editor_.timeline.add_or_update_key(kTransformPositionX).ok, "animate source");
    const auto before = editor_.session.document();
    const auto undo = editor_.session.undo_size();
    sync_panels(); canvas_->submit_scene();
    const auto click = [&](QMenu* menu, QAction* action) {
      const auto point = menu->actionGeometry(action).center();
      QMouseEvent press(QEvent::MouseButtonPress, point, menu->mapToGlobal(point),
          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(menu, &press);
      QMouseEvent release(QEvent::MouseButtonRelease, point, menu->mapToGlobal(point),
          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(menu, &release);
    };
    int prompts{};
    QTimer timer;
    timer.setInterval(10);
    connect(&timer, &QTimer::timeout, this, [&] {
      auto* menu = findChild<QMenu*>(QStringLiteral("HierarchyAnimationMenu"));
      if (!menu || !menu->isVisible()) return;
      timer.stop(); ++prompts;
      check(editor_.session.document() == before && editor_.session.undo_size() == undo, "no commit while menu open");
      QDir().mkpath(QStringLiteral("evidence/ui/HIER-001"));
      check(menu->grab().save(QStringLiteral("evidence/ui/HIER-001/production-menu.png")), "production menu capture");
      click(menu, menu->actions().front());
    });
    // Canonical production QAction, invoked through a native menu pointer path.
    QMenu creation(this);
    creation.addAction(creation_actions_->create_group_action());
    creation.popup(mapToGlobal(QPoint{width()/2, height()/2}));
    QApplication::processEvents();
    timer.start();
    click(&creation, creation_actions_->create_group_action());
    check(prompts == 1 && editor_.session.document().parent_of(child).has_value(), "production action prompts and wraps");
    check(editor_.session.undo_size() == undo + 1, "one undo step");
    check(editor_.session.undo().ok && editor_.session.document() == before, "undo restores source");
    check(editor_.session.redo().ok && editor_.session.document().parent_of(child).has_value(), "redo restores wrap");
    check(editor_.session.set_selection(child).ok, "select compensated source");
    canvas_->activate_move_tool();
    sync_panels(); canvas_->submit_scene();
    QApplication::processEvents();
    const auto before_move = editor_.session.document();
    const auto prefix = before_move.transform_of(child)->animation_space;
    const Point local_point{17, 11};
    const auto start_world = transform_point(*before_move.world_matrix(child), local_point);
    const Point end_world{start_world.x + 77, start_world.y + 43};
    const auto start = canvas_->view_point_for_world(start_world);
    const auto end = canvas_->view_point_for_world(end_world);
    const auto mouse = [&](QEvent::Type type, QPointF position) {
      QMouseEvent event(type, position, canvas_->mapToGlobal(position.toPoint()),
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    mouse(QEvent::MouseButtonPress, start);
    mouse(QEvent::MouseMove, end);
    mouse(QEvent::MouseButtonRelease, end);
    const auto sampled = sampled_document_at_frame(editor_.session.document(), editor_.timeline.current_frame(), 0, {});
    const auto moved = transform_point(*sampled->world_matrix(child), local_point);
    check(std::abs(moved.x-end_world.x) < 1e-6 && std::abs(moved.y-end_world.y) < 1e-6,
        "canvas drag uses compensated input coordinates");
    check(editor_.session.document().transform_of(child)->animation_space == prefix, "drag retains compensation");
    check(editor_.session.undo().ok && editor_.session.document() == before_move, "drag undo restores compensated animation");
    // A plain canvas click picks the outermost Group (canvas_pick_owner), so the
    // drag above selected the wrapping Group and undo does not restore the
    // selection. Reselect the source: a Group's origin circle center moves the
    // Group ("Move Selection") instead of its pivot.
    check(editor_.session.set_selection(child).ok, "reselect compensated source");
    // Refresh panels as well as the canvas, so the pivot handle is read from the
    // restored selection rather than from the overlay of the undone drag.
    sync_panels(); canvas_->submit_scene(); canvas_->update_overlays();
    QApplication::processEvents();
    const auto pivot = canvas_->transform_handle_geometry(9);
    check(pivot.has_value(), "compensated pivot handle available");
    if (pivot) {
      const auto& start_origin = before_move.transform_of(child)->origin;
      const auto expected = canvas_->view_point_for_world(
          transform_point(*before_move.world_matrix(child), start_origin));
      const QPointF shown = pivot->center();
      if (std::hypot(shown.x() - expected.x(), shown.y() - expected.y()) > 1.0) {
        std::fprintf(stderr, "HIER-001 desktop: pivot handle at %.2f,%.2f but origin is shown at %.2f,%.2f\n",
            shown.x(), shown.y(), expected.x(), expected.y());
        check(false, "pivot handle sits on the compensated origin");
      }
    }
    if (pivot) {
      // Press on the exact displayed origin: the handle QRect's integer center
      // can sit up to half a pixel off it, which would offset the moved pivot.
      const auto& press_origin = before_move.transform_of(child)->origin;
      const QPointF pivot_start = canvas_->view_point_for_world(
          transform_point(*before_move.world_matrix(child), press_origin));
      const auto pivot_end = pivot_start + QPointF{18, 11};
      const auto pivot_undo = editor_.session.undo_size();
      const bool box_mode =
          editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::transform_box;
      const bool overlay_shown = canvas_->selection_overlay().overlay_visible();
      const bool open_before_press = editor_.session.transaction_active();
      mouse(QEvent::MouseButtonPress, pivot_start);
      // A pivot handle drag opens "Move Pivot" at the press; a selection move
      // opens its transaction only once the pointer moves.
      const bool open_after_press = editor_.session.transaction_active();
      std::fprintf(stderr, "HIER-001 desktop: pivot press box_mode=%d overlay=%d "
          "tx_before=%d tx_after=%d source_selected=%d press=%.2f,%.2f handle=%d,%d\n",
          box_mode, overlay_shown, open_before_press, open_after_press,
          editor_.session.selection().primary == child,
          pivot_start.x(), pivot_start.y(), pivot->center().x(), pivot->center().y());
      mouse(QEvent::MouseMove, pivot_end);
      mouse(QEvent::MouseButtonRelease, pivot_end);
      const auto after_pivot = sampled_document_at_frame(editor_.session.document(), editor_.timeline.current_frame(), 0, {});
      const auto* transform = after_pivot->transform_of(child);
      const auto world_before = *before_move.world_matrix(child);
      const auto world_after = *after_pivot->world_matrix(child);
      const std::string history_label{editor_.session.undo_label()};
      const auto& origin_before = before_move.transform_of(child)->origin;
      const auto displayed_pivot = canvas_->view_point_for_world(transform_point(world_after, transform->origin));
      // A press that misses the pivot handle moves the selection instead ("Move Selection").
      std::fprintf(stderr, "HIER-001 desktop: pivot drag history=\"%s\" undo=%zu->%zu "
          "origin=%.4f,%.4f->%.4f,%.4f world_t=%.4f,%.4f->%.4f,%.4f pointer=%.2f,%.2f shown=%.4f,%.4f\n",
          history_label.c_str(), pivot_undo, editor_.session.undo_size(),
          origin_before.x, origin_before.y, transform->origin.x, transform->origin.y,
          world_before.tx, world_before.ty, world_after.tx, world_after.ty,
          pivot_end.x(), pivot_end.y(), displayed_pivot.x(), displayed_pivot.y());
      check(history_label == "Move Pivot", "pivot handle drag records Move Pivot");
      check(std::abs(world_before.a-world_after.a) < 1e-6 && std::abs(world_before.b-world_after.b) < 1e-6 &&
          std::abs(world_before.c-world_after.c) < 1e-6 && std::abs(world_before.d-world_after.d) < 1e-6 &&
          std::abs(world_before.tx-world_after.tx) < 1e-6 && std::abs(world_before.ty-world_after.ty) < 1e-6,
          "compensated pivot drag leaves artwork unchanged");
      check(std::hypot(displayed_pivot.x()-pivot_end.x(), displayed_pivot.y()-pivot_end.y()) < 1e-6 &&
          transform->origin != before_move.transform_of(child)->origin, "pivot follows pointer in compensated space");
      check(transform->animation_space == prefix, "pivot drag retains compensation");
      check(editor_.session.undo_size() == pivot_undo + 1 && editor_.session.undo().ok && editor_.session.document() == before_move,
          "one undo restores pivot and animation");
    }
    std::fprintf(stdout, "HIER-001 desktop smoke: %s\n", passed ? "passed" : "failed");
    QCoreApplication::exit(passed ? 0 : 1);
  }
