  void run_nested_source_editing_smoke() {
    using namespace vecto::core;
    bool passed = true;
    const char* fixture = "setup";
    const auto check = [&](bool ok, const char* message) {
      if (!ok) { passed = false; std::fprintf(stderr, "CANVAS-005 %s: %s\n", fixture, message); }
      return ok;
    };
    const auto mouse = [&](QEvent::Type type, QPointF point) {
      QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    std::vector<double> timings;
    const auto drag = [&](QPointF start, QPointF delta, bool cancel = false) {
      mouse(QEvent::MouseButtonPress, start);
      for (int sample = 1; sample <= 12; ++sample) {
        QElapsedTimer timer; timer.start();
        mouse(QEvent::MouseMove, start + delta * (sample / 12.0));
        QApplication::processEvents();
        timings.push_back(timer.nsecsElapsed() / 1e6);
      }
      if (cancel) {
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &escape);
      }
      mouse(QEvent::MouseButtonRelease, start + delta);
      QApplication::processEvents();
    };
    const auto sync = [&] {
      sync_panels(); canvas_->submit_scene(); canvas_->update_overlays();
      QApplication::processEvents();
    };
    resize(1920, 1080); activateWindow();
    for (int kind = 0; kind < 6; ++kind) {
      fixture = std::array{"SDF Blend", "Path Outline", "Boolean", "Bend", "Cloner", "empty Trim"}[kind];
      if (!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok &&
                 editor_.creation.create_rectangle().ok, "first source")) continue;
      const auto child = *editor_.session.selection().primary;
      check(editor_.creation.create_circle(CreationMode::sibling).ok && editor_.properties.set_properties({
          {std::string(kTransformPositionX), 610.0}}).ok, "second source");
      const auto sibling = *editor_.session.selection().primary;
      check(editor_.session.set_selection({child, sibling}, child).ok, "source selection");
      const auto created = kind == 2 ? editor_.creation.create_boolean()
          : kind == 3 ? editor_.creation.create_bend()
          : editor_.creation.create_generate(kind == 0 ? GenerateModifierKind::sdf_blend
              : kind == 1 ? GenerateModifierKind::path_outline
              : kind == 4 ? GenerateModifierKind::cloner : GenerateModifierKind::trim);
      if (!check(created.ok, "procedural parent")) continue;
      const auto parent = *editor_.session.selection().primary;
      if (kind == 5) check(editor_.properties.set_properties({
          {std::string(kTrimStart), 0.0}, {std::string(kTrimEnd), 0.0}}).ok, "empty output");
      check(editor_.properties.set_properties({{std::string(kTransformRotation), 12.0},
          {std::string(kTransformScaleX), 1.1}, {std::string(kTransformScaleY), 0.9}}).ok,
          "transformed parent");
      canvas_->activate_move_tool(); editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
      sync(); canvas_->fit_canvas();
      const auto row = object_manager_->tree()->rowIndex(QString::fromStdString(child.text()));
      if (!check(row.isValid(), "Object Manager child row")) continue;
      object_manager_->tree()->scrollTo(row); QApplication::processEvents();
      const auto point = object_manager_->tree()->visualRect(row).center();
      for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent click(type, point, object_manager_->tree()->viewport()->mapToGlobal(point), Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(object_manager_->tree()->viewport(), &click);
      }
      sync();
      if (!check(editor_.session.selection().primary == child &&
                 editor_.tools.widget_mode() == CanvasWidgetMode::transform_box, "manager activates child box")) continue;
      check(editor_.session.document().transform_of(child)->affine.has_value(), "exact reparent matrix retained");
      const auto original = editor_.session.document();
      const auto history = editor_.session.undo_size();
      const auto quad = canvas_->selection_overlay().selection_quad();
      // Interior, away from the pivot and all edge/parameter handles.
      const QPointF start = quad[0] * 0.6 + quad[2] * 0.4;
      drag(start, {37, 19});
      const auto moved = editor_.session.document();
      const bool did_move = check(moved.transform_of(child)->position != original.transform_of(child)->position,
                                 "nested child moves through replaced output");
      check(moved.transform_of(parent) && *moved.transform_of(parent) == *original.transform_of(parent) &&
            *moved.find_primitive(sibling) == *original.find_primitive(sibling) &&
            moved.parent_of(child) == parent, "move preserves parent and sibling intent");
      if (did_move) {
        check(editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == original,
              "move is one undo entry");
        check(editor_.session.redo().ok && editor_.session.document() == moved && editor_.session.undo().ok, "move redo");
      }
      sync();
      drag(start, {37, 19}, true);
      check(editor_.session.document() == original, "Escape cancels move");
      sync();
      const auto corner = canvas_->transform_handle_geometry(4);
      if (check(corner.has_value(), "child Shape corner")) {
        drag(corner->center(), {32, 24});
        const auto resized = editor_.session.document();
        const bool did_resize = check(resized.find_primitive(child)->width > original.find_primitive(child)->width &&
            resized.transform_of(child)->scale == original.transform_of(child)->scale,
            "Shape resizes native dimensions after reparenting");
        check(*resized.transform_of(parent) == *original.transform_of(parent) &&
              *resized.find_primitive(sibling) == *original.find_primitive(sibling), "resize preserves other intent");
        if (did_resize) {
          check(editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == original,
                "Shape undo restores exact affine intent");
          check(editor_.session.redo().ok && editor_.session.document() == resized && editor_.session.undo().ok, "Shape redo");
        }
        sync(); drag(corner->center(), {32, 24}, true);
        check(editor_.session.document() == original, "Escape cancels Shape resize");
      }
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::transform); sync();
      if (const auto handle = canvas_->transform_handle_geometry(4)) {
        drag(handle->center(), {32, 24});
        if (check(editor_.session.document().transform_of(child)->scale != original.transform_of(child)->scale &&
                  editor_.session.document().find_primitive(child)->width == original.find_primitive(child)->width,
                  "Transform resizes scale, not dimensions")) check(editor_.session.undo().ok, "Transform undo");
      }
      check(editor_.session.set_selection(sibling).ok, "primitive child selection");
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape); sync();
      const auto primitive_before = editor_.session.document();
      if (const auto handle = canvas_->transform_handle_geometry(4)) {
        drag(handle->center(), {32, 24});
        if (check(editor_.session.document().find_primitive(sibling)->width > primitive_before.find_primitive(sibling)->width,
                  "primitive child Shape resize")) check(editor_.session.undo().ok, "primitive Shape undo");
      } else check(false, "primitive Shape handle");
      editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets); sync();
      if (const auto handle = canvas_->primitive_parameter_handle_geometry(0)) {
        drag(handle->center(), {24, 0});
        check(editor_.session.document().find_primitive(sibling)->width != primitive_before.find_primitive(sibling)->width,
              "primitive parameter handle edits source");
      } else check(false, "primitive parameter handle");
    }
    fixture = "Artboard Instance";
    if (check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok &&
              editor_.creation.create_rectangle().ok &&
              editor_.artboards.create_artboard_from_selection("Nested source").ok,
              "linked placement fixture without text")) {
      if (check(editor_.session.document().texts().empty(), "fixture contains no text objects")) {
        const auto placement = *editor_.session.selection().primary;
        const auto source = editor_.session.document().find_group(placement)->composition->source;
        canvas_->activate_move_tool(false);
        editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
        sync(); canvas_->frame_item(editor_.session.active_artboard_id());
        const auto& items = editor_.frame.scene().items;
        const auto placed = std::ranges::find(items, placement, &DrawItem::owner);
        if (check(placed != items.end() && placed->composition_input,
                  "evaluated linked placement")) {
          const auto point = canvas_->view_point_for_world(transform_point(
              placed->world_matrix, {450, 300}));
          const auto hover = [&] {
            QMouseEvent event(QEvent::MouseMove, point, canvas_->mapToGlobal(point.toPoint()),
                Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas_, &event);
          };
          hover();
          check(canvas_->cursor() == system_cursor(Qt::ArrowCursor), "no-text placement move cursor");
          // Exercise reset independently of the still-unreproduced original caret trigger.
          canvas_->setCursor(system_cursor(Qt::IBeamCursor)); hover();
          check(canvas_->cursor() == system_cursor(Qt::ArrowCursor),
                "stale cursor resets with no text and unchanged hover handle");
          const auto original = editor_.session.document();
          const auto history = editor_.session.undo_size();
          mouse(QEvent::MouseButtonPress, point);
          mouse(QEvent::MouseButtonRelease, point);
          mouse(QEvent::MouseButtonDblClick, point);
          mouse(QEvent::MouseButtonRelease, point);
          check(editor_.session.active_artboard_id() == source && editor_.session.selection().ordered.empty(),
                "double-click opens source instead of entering an empty group");
          check(editor_.session.document().texts().empty() && !editor_.session.text_edit() && !canvas_->text_tool_active() &&
                 editor_.session.document() == original && editor_.session.undo_size() == history,
                "source navigation does not edit text or document history");
          const auto* board = editor_.session.document().find_artboard(source);
          const auto center = canvas_->view_point_for_world(transform_point(
              affine_from(board->transform), {board->width * .5, board->height * .5}));
          check(QRectF(canvas_->rect()).contains(center), "source canvas is framed");
        }
      }
    }
    std::ranges::sort(timings);
    if (!timings.empty()) std::fprintf(stdout, "CANVAS-005 pointer dispatch p95 %.3f ms (%zu samples; not input-to-present)\n",
        timings[static_cast<std::size_t>((timings.size()-1)*.95)], timings.size());
    std::fprintf(stdout, "CANVAS-005 nested source gestures: %s\n", passed ? "pass" : "fail");
    std::fflush(stdout);
    QApplication::exit(passed ? 0 : 1);
  }
