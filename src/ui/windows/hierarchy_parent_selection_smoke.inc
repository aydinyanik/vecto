    // Production parent-selection slice. Coordinates passed to mouse are logical
    // canvas pixels; fixture positions and proxy bounds remain document/world units.
    {
      require(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok,
          "parent selection fresh document");
      resize(1920,1080); apply_layout();
      require(editor_.creation.create_group(CreationMode::normal).ok && editor_.properties.set_properties({
          {std::string(kTransformPositionX), 0.0},
          {std::string(kTransformPositionY), 0.0}}).ok, "root Group fixture");
      const auto group = *editor_.session.selection().primary;
      require(editor_.creation.create_rectangle(CreationMode::child).ok && editor_.properties.set_properties({
          {std::string(kTransformPositionX), 650.0},
          {std::string(kTransformPositionY), 400.0},
          {std::string(kPrimitiveWidth), 160.0},
          {std::string(kPrimitiveHeight), 120.0}}).ok, "direct rectangle fixture");
      const auto child = *editor_.session.selection().primary;
      require(editor_.session.select(group, SelectionGesture::replace).ok &&
          editor_.creation.create_group(CreationMode::child).ok, "nested Group fixture");
      const auto nested = *editor_.session.selection().primary;
      require(editor_.creation.create_rectangle(CreationMode::child).ok && editor_.properties.set_properties({
          {std::string(kTransformPositionX), 1050.0},
          {std::string(kTransformPositionY), 400.0},
          {std::string(kPrimitiveWidth), 160.0},
          {std::string(kPrimitiveHeight), 120.0}}).ok, "nested rectangle fixture");
      const auto nested_child = *editor_.session.selection().primary;
      require(editor_.creation.create_group(CreationMode::normal).ok && editor_.properties.set_properties({
          {std::string(kTransformPositionX), 1260.0},
          {std::string(kTransformPositionY), 700.0}}).ok, "separate empty root Group");
      const auto empty = *editor_.session.selection().primary;
      require(!editor_.session.document().parent_of(empty), "explicit Normal does not wrap or nest empty Group");
      canvas_->activate_move_tool();
      editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::transform);
      sync_panels(); canvas_->fit_canvas(); settle_compositor_for_capture();
      const auto sync = [&] { sync_panels(); canvas_->submit_scene(); canvas_->update_overlays(); };
      const auto clear = [&] { require(editor_.session.clear_selection().ok, "clear selection"); sync(); };
      const auto mouse = [&](QEvent::Type type, QPointF point,
                             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        require(canvas_->rect().contains(point.toPoint()), "parent gesture stays inside canvas");
        QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
            type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, modifiers);
        QApplication::sendEvent(canvas_, &event);
        QApplication::processEvents();
      };
      const auto drag = [&](QPointF start, QPointF end,
                            Qt::KeyboardModifiers modifiers = Qt::NoModifier, bool cancel = false) {
        const auto before_drag = cancel ? std::optional{editor_.session.document()} : std::nullopt;
        canvas_->setFocus();
        mouse(QEvent::MouseButtonPress, start, modifiers);
        mouse(QEvent::MouseMove, end, modifiers);
        if (cancel) {
          QElapsedTimer timer; timer.start();
          while (timer.elapsed() < 35) { QApplication::processEvents(); QThread::msleep(2); }
          require(editor_.session.transaction_active() && editor_.session.document() != *before_drag,
              "empty move previews changed intent before Escape");
          key(canvas_, Qt::Key_Escape);
        }
        mouse(QEvent::MouseButtonRelease, end, modifiers);
        sync();
      };
      const auto marquee = [&](Point start, Point end,
                               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        drag(canvas_->view_point_for_world(start), canvas_->view_point_for_world(end), modifiers);
      };
      const auto only = [&](const Uuid& id) {
        return editor_.session.selection().ordered.size() == 1 && editor_.session.selection().primary == id;
      };
      const auto both = [&] {
        const auto& ids = editor_.session.selection().ordered;
        return ids.size() == 2 && std::ranges::find(ids, group) != ids.end() &&
            std::ranges::find(ids, empty) != ids.end();
      };
      const auto fixture = editor_.session.document();
      const auto fixture_selection = editor_.session.selection();
      const auto history = editor_.session.undo_size();
      const auto redo = editor_.session.redo_size();
      const auto dirty = editor_.session.dirty();
      clear(); click_canvas(center(child), Qt::NoModifier);
      require(only(group), "direct child click selects outermost Group as unit");
      clear(); click_canvas(center(nested_child), Qt::NoModifier);
      require(only(group), "nested child click selects outermost Group");
      clear(); marquee({540,310}, {760,490});
      require(editor_.session.selection().ordered.empty(), "LTR containing one child does not contain whole branch");
      clear(); marquee({540,310}, {660,490});
      require(editor_.session.selection().ordered.empty(), "LTR partial child cannot select Group");
      clear(); marquee({660,310}, {540,490});
      require(only(group), "RTL partial child intersection selects Group");
      clear(); marquee({540,310}, {1160,490});
      require(only(group), "LTR full branch selects one Group, not descendants");

      // Use the normal double-click sequence, including its first single click.
      const auto double_click_group = [&](Point world) {
        click_canvas(world, Qt::NoModifier);
        const auto point = canvas_->view_point_for_world(world);
        mouse(QEvent::MouseButtonDblClick, point);
        mouse(QEvent::MouseButtonRelease, point);
        require(editor_.session.selection().ordered.empty(), "enter Group scope clears selection");
      };
      double_click_group(center(child));
      click_canvas(center(child), Qt::NoModifier);
      require(only(child), "Group scope click selects direct child");
      clear(); click_canvas(center(nested_child), Qt::NoModifier);
      require(only(nested), "Group scope treats nested Group as unit");
      double_click_group(center(nested_child));
      click_canvas(center(nested_child), Qt::NoModifier);
      require(only(nested_child), "nested scope exposes its direct child");
      key(canvas_, Qt::Key_Escape);
      require(only(nested), "Escape exits nested scope and selects nested Group");
      key(canvas_, Qt::Key_Escape);
      require(only(group), "Escape exits outer scope and selects Group");
      clear(); click_canvas(center(nested_child), Qt::NoModifier);
      require(only(group), "root ownership restored after scope exit");

      const auto& scene = editor_.frame.scene();
      const auto proxy = std::ranges::find_if(scene.manipulation_proxies,
          [&](const auto& value) { return value.owner == empty; });
      require(proxy != scene.manipulation_proxies.end() && proxy->empty_parent,
          "empty Group publishes empty-parent manipulation proxy");
      require(std::ranges::none_of(scene.items, [&](const auto& item) {
        return item.owner == empty || item.source == empty;
      }), "empty Group produces no DrawItems");
      const auto origin = transform_point(proxy->world_matrix,
          editor_.session.document().transform_of(empty)->origin);
      clear(); click_canvas(origin, Qt::NoModifier);
      require(only(empty), "unselected empty origin marker is clickable");
      sync(); capture("parent-selection");
      clear(); marquee({1220,660}, {1300,740});
      require(only(empty), "LTR contains unselected empty marker");
      clear(); marquee({1300,660}, {1260,740});
      require(only(empty), "RTL intersects unselected empty marker");
      clear(); marquee({1220,660}, {1260,740});
      require(editor_.session.selection().ordered.empty(), "LTR half marker is not containment");
      clear(); marquee({540,310}, {1320,760});
      require(both(), "mixed marquee includes empty marker and populated Group");
      clear(); click_canvas(origin, Qt::NoModifier);
      marquee({540,310}, {1160,490}, Qt::ShiftModifier);
      require(both() && editor_.session.selection().primary == group, "Shift marquee adds Group to empty marker");
      marquee({540,310}, {1160,490}, Qt::ControlModifier);
      require(only(empty), "Ctrl marquee removes selected Group and preserves marker");
      marquee({540,310}, {1160,490}, Qt::ControlModifier);
      require(both(), "Ctrl marquee adds absent Group");

      for (double zoom : {0.5, 1.0}) {
        clear();
        const auto zoom_history = editor_.session.undo_size();
        canvas_->set_zoom_scale(zoom); sync();
        const auto image = capture(zoom == 0.5 ? "parent-selection-unselected-half"
                                               : "parent-selection-unselected");
        const QPointF point = canvas_->view_point_for_world(origin);
        // The existing production diagnostic readback includes renderer overlays.
        // Measure the isolated unselected marker against its flat artboard backdrop.
        const double dpr = canvas_->devicePixelRatioF();
        const QPoint pixel(qRound(point.x()*dpr), qRound(point.y()*dpr));
        const int radius = qRound(18*dpr);
        require(image.rect().contains(pixel-QPoint(radius,radius)) &&
            image.rect().contains(pixel+QPoint(radius,radius)), "marker pixel ROI in diagnostic frame");
        const auto background = image.pixelColor(pixel+QPoint(radius,radius));
        QRect ink;
        for (int y = pixel.y()-radius; y <= pixel.y()+radius; ++y)
          for (int x = pixel.x()-radius; x <= pixel.x()+radius; ++x) {
            const auto color = image.pixelColor(x,y);
            if (std::abs(color.red()-background.red()) + std::abs(color.green()-background.green()) +
                std::abs(color.blue()-background.blue()) > 60)
              ink = ink.united(QRect(x,y,1,1));
          }
        require(!ink.isEmpty() && std::abs(ink.width()/dpr-14.0) <= 2.0 &&
            std::abs(ink.height()/dpr-14.0) <= 2.0, "unselected empty marker remains 14 logical pixels across zoom");
        require(editor_.session.document() == fixture && editor_.session.undo_size() == zoom_history &&
            editor_.session.redo_size() == redo, "marker capture and zoom preserve intent and history");
        click_canvas(origin, Qt::NoModifier); sync();
        require(only(empty), "empty marker hit follows zoom");
        const auto quad = canvas_->selection_overlay().selection_quad();
        require(std::abs(std::hypot(quad[1].x()-quad[0].x(),quad[1].y()-quad[0].y())-64.0) < 1e-6 &&
            std::abs(std::hypot(quad[3].x()-quad[0].x(),quad[3].y()-quad[0].y())-64.0) < 1e-6,
            "selected empty circle remains 64 logical pixels across zoom");
        const auto move = canvas_->transform_handle_geometry(9);
        require(move && (QPointF(move->center())-point).manhattanLength() <= 1.0,
            "circle center follows sampled object origin");
        capture(zoom == 0.5 ? "parent-circle-half" : "parent-circle");
      }
      // Selection records history; navigation and captures never author geometry.
      const auto selection_history = editor_.session.undo_size();
      const auto selected = editor_.session.selection();
      require(editor_.session.document() == fixture && selection_history > history &&
          editor_.session.redo_size() == redo &&
          editor_.session.dirty() == dirty && !editor_.session.transaction_active(),
          "selection, scope, marker captures and zoom preserve authored intent");
      for (auto remaining = selection_history; remaining > history; --remaining)
        require(editor_.session.undo().ok && editor_.session.undo_size() == remaining-1 &&
            editor_.session.document() == fixture && editor_.session.dirty() == dirty && !editor_.session.transaction_active(),
            "every selection undo preserves authored intent");
      require(editor_.session.selection() == fixture_selection, "selection undo restores fixture selection");
      for (auto restored = history; restored < selection_history; ++restored)
        require(editor_.session.redo().ok && editor_.session.undo_size() == restored+1 &&
            editor_.session.document() == fixture && editor_.session.dirty() == dirty && !editor_.session.transaction_active(),
            "every selection redo preserves authored intent");
      require(editor_.session.selection() == selected && editor_.session.redo_size() == redo,
          "selection redo restores the selected marker and exact history");
      sync();

      // Select a direct child through the production Object Manager, then use its
      // active frame away from the pivot so canvas ownership cannot replace it.
      object_manager_->tree()->expandAll();
      const auto row = object_manager_->tree()->rowIndex(QString::fromStdString(child.text()));
      require(row.isValid(), "direct child Object Manager row");
      object_manager_->tree()->scrollTo(row);
      const auto row_rect = object_manager_->tree()->visualRect(row);
      const QPoint row_point(hierarchy_control_x(kHierarchyNameLeft,
          row.data(kHierarchyDepthRole).toInt())+hierarchy_px(8), row_rect.center().y());
      for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, row_point, object_manager_->tree()->viewport()->mapToGlobal(row_point), Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(object_manager_->tree()->viewport(), &event);
      }
      sync(); require(only(child), "Object Manager directly selects child");
      require(editor_.session.document() == fixture && editor_.session.undo_size() == selection_history+1,
          "Object Manager direct selection preserves intent with one selection undo");
      auto quad = canvas_->selection_overlay().selection_quad();
      auto start = quad[0]*0.7 + quad[2]*0.3;
      drag(start, start+QPointF(31,19));
      require(only(child) && editor_.session.document().transform_of(child)->position !=
          fixture.transform_of(child)->position &&
          *editor_.session.document().transform_of(group) == *fixture.transform_of(group),
          "hierarchy-selected child moves without reselecting or moving parent");
      require(editor_.session.undo().ok && editor_.session.document() == fixture, "direct child move undo");
      require(editor_.session.select(empty, SelectionGesture::replace).ok, "select empty for transforms");
      editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box); sync();
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape); sync();
      start = canvas_->transform_handle_geometry(9)->center();
      const auto move_history = editor_.session.undo_size();
      drag(start, start+QPointF(37,23));
      require(only(empty) && editor_.session.document().transform_of(empty)->position !=
          fixture.transform_of(empty)->position && editor_.session.undo_size() == move_history+1,
           "empty Shape center moves in one transaction");
      require(editor_.session.undo().ok && editor_.session.document() == fixture, "empty move undo restores intent");
      sync();
      drag(start, start+QPointF(37,23), Qt::NoModifier, true);
      require(editor_.session.document() == fixture && editor_.session.undo_size() == move_history &&
          !editor_.session.transaction_active(), "Escape cancels empty move without history");
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape); sync();
      for (std::size_t index = 0; index < 8; ++index)
        require(!canvas_->transform_handle_geometry(index), "Shape circle has no resize handles");
      auto handle = canvas_->transform_handle_geometry(8);
      require(handle.has_value(), "empty rotation handle exists");
      drag(handle->center(), QPointF(handle->center())+QPointF(35,15));
      require(editor_.session.document().transform_of(empty)->rotation !=
          fixture.transform_of(empty)->rotation && editor_.session.undo_size() == move_history+1,
          "empty rotation handle authors rotation");
      require(editor_.session.undo().ok && editor_.session.document() == fixture, "empty rotation undo");
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::transform); sync();
      require(editor_.timeline.set_auto_key(true).ok && editor_.timeline.set_current_frame(10).ok, "empty Auto Key setup");
      sync();
      const auto key_before = editor_.session.document();
      const auto key_history = editor_.session.undo_size();
      handle = canvas_->transform_handle_geometry(3);
      require(handle.has_value(), "empty Transform scale handle exists");
      drag(handle->center(), QPointF(handle->center())+QPointF(27,17));
      const auto* track = editor_.session.document().find_base_animation_track(empty,kTransformScaleX);
      const auto* scale_y = editor_.session.document().find_base_animation_track(empty,kTransformScaleY);
      require(track && std::ranges::any_of(track->keys, [](const auto& value) { return value.frame == 10; }) &&
          scale_y && std::ranges::any_of(scale_y->keys, [](const auto& value) { return value.frame == 10; }) &&
          editor_.session.undo_size() == key_history+1 &&
          *editor_.session.document().transform_of(empty) == *key_before.transform_of(empty) &&
          editor_.session.displayed_document().transform_of(empty)->scale != key_before.transform_of(empty)->scale &&
          !editor_.session.document().find_base_animation_track(empty,kTransformPositionX) &&
          !editor_.session.document().find_base_animation_track(empty,kTransformOriginX) &&
          !editor_.session.document().find_base_animation_track(empty,kPrimitiveWidth),
          "empty Transform resize Auto Keys both scale axes and preserves authored base");
      require(editor_.session.undo().ok && editor_.session.document() == key_before &&
          !editor_.session.transaction_active(), "empty Auto Key gesture undo removes keys and transform together");
      require(editor_.timeline.set_auto_key(false).ok, "disable smoke Auto Key");

      // The children are deliberately far from the parent's origin. Neither
      // their bounds center nor an opposite box anchor may drive these gestures.
      require(editor_.timeline.set_current_frame(0).ok && editor_.session.set_selection(group).ok &&
          editor_.properties.set_properties({{std::string(kTransformPositionX), 850.0},
              {std::string(kTransformPositionY), 600.0}}).ok, "position parent origin inside viewport");
      editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape); sync();
      const auto parent_before = editor_.session.document();
      const auto parent_history = editor_.session.undo_size();
      const auto parent_origin = transform_point(*parent_before.world_matrix(group),
          parent_before.transform_of(group)->origin);
      const auto child_world = transform_point(*parent_before.world_matrix(child), {});
      const auto points_equal = [](Point a, Point b) { return std::hypot(a.x-b.x, a.y-b.y) < 1e-6; };
      start = canvas_->transform_handle_geometry(9)->center();
      require((start-canvas_->view_point_for_world(parent_origin)).manhattanLength() <= 1.0,
          "populated parent circle centered on origin, not child bounds");
      capture("parent-populated-shape-circle");
      drag(start, start+QPointF(31,19));
      const auto moved_origin = transform_point(*editor_.session.document().world_matrix(group),
          editor_.session.document().transform_of(group)->origin);
      const auto moved_child = transform_point(*editor_.session.document().world_matrix(child), {});
      require(only(group) && points_equal({moved_child.x-child_world.x, moved_child.y-child_world.y},
          {moved_origin.x-parent_origin.x, moved_origin.y-parent_origin.y}) &&
          editor_.session.document().transform_of(group)->origin == parent_before.transform_of(group)->origin &&
          *editor_.session.document().transform_of(child) == *parent_before.transform_of(child) &&
          editor_.session.undo_size() == parent_history+1, "center moves parent and children without editing pivot");
      require(editor_.session.undo().ok && editor_.session.document() == parent_before, "parent center move undo");
      sync();
      handle = canvas_->transform_handle_geometry(8);
      const auto center_view = canvas_->view_point_for_world(parent_origin);
      drag(handle->center(), center_view+QPointF(56,0));
      const auto rotated_child = transform_point(*editor_.session.document().world_matrix(child), {});
      require(std::abs(editor_.session.document().transform_of(group)->rotation-90.0) < 1.0 &&
          points_equal(transform_point(*editor_.session.document().world_matrix(group),
              editor_.session.document().transform_of(group)->origin), parent_origin) &&
          std::abs(std::hypot(rotated_child.x-parent_origin.x, rotated_child.y-parent_origin.y)-
              std::hypot(child_world.x-parent_origin.x, child_world.y-parent_origin.y)) < 1e-6,
          "Shape rotation turns distant children about parent origin");
      require(editor_.session.undo().ok && editor_.session.document() == parent_before, "parent rotation undo");
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::transform); sync();
      handle = canvas_->transform_handle_geometry(3);
      require(handle && !canvas_->transform_handle_geometry(4), "Transform circle has only distinct ring scale");
      capture("parent-populated-transform-circle");
      start = handle->center();
      drag(start, start+QPointF(32,0));
      const auto scaled_child = transform_point(*editor_.session.document().world_matrix(child), {});
      require(points_equal(editor_.session.document().transform_of(group)->scale, {2,2}) &&
          editor_.session.document().transform_of(group)->position == parent_before.transform_of(group)->position &&
          editor_.session.document().transform_of(group)->origin == parent_before.transform_of(group)->origin &&
          points_equal(scaled_child, {parent_origin.x+2*(child_world.x-parent_origin.x),
                              parent_origin.y+2*(child_world.y-parent_origin.y)}) &&
          *editor_.session.document().transform_of(child) == *parent_before.transform_of(child) &&
          editor_.session.undo_size() == parent_history+1, "ring scale doubles children about origin without position compensation");
      require(editor_.session.undo().ok && editor_.session.document() == parent_before, "parent scale undo");
      require(editor_.session.redo().ok && points_equal(editor_.session.document().transform_of(group)->scale, {2,2}),
          "parent scale redo");
      require(editor_.session.undo().ok, "restore parent scale before cancel"); sync();
      drag(start, start+QPointF(32,0), Qt::NoModifier, true);
      require(editor_.session.document() == parent_before && editor_.session.undo_size() == parent_history &&
          !editor_.session.transaction_active(), "Escape cancels circle scale");
      editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
      require(editor_.timeline.set_auto_key(true).ok && editor_.properties.set_properties({
          {std::string(kTransformPositionX), 851.0}}).ok &&
          editor_.timeline.set_current_frame(10).ok, "animated parent center setup");
      sync();
      const auto animated_before = editor_.session.document();
      start = canvas_->transform_handle_geometry(9)->center();
      drag(start, start+QPointF(40,0));
      const auto* move_track = editor_.session.document().find_base_animation_track(group,kTransformPositionX);
      require(move_track && std::ranges::any_of(move_track->keys,
          [](const auto& value) { return value.frame == 10; }) &&
          !editor_.session.document().find_base_animation_track(group,kTransformOriginX) &&
          editor_.session.document().transform_of(group)->origin == parent_before.transform_of(group)->origin,
          "Shape center Auto Keys parent movement, never pivot");
      require(editor_.timeline.set_current_frame(0).ok, "sample earlier parent position"); sync();
      const auto& displayed = editor_.session.displayed_document();
      const auto sampled_origin = transform_point(*displayed.world_matrix(group),
          displayed.transform_of(group)->origin);
      require(displayed.transform_of(group)->position != editor_.session.document().transform_of(group)->position &&
          (QPointF(canvas_->transform_handle_geometry(9)->center())-
              canvas_->view_point_for_world(sampled_origin)).manhattanLength() <= 1.0,
          "circle paint and hit geometry follow sampled animation, not authored base");
      capture("parent-sampled-shape-circle");
      require(editor_.session.undo().ok && editor_.session.document() == animated_before &&
          editor_.timeline.set_auto_key(false).ok, "animated center move undo restores tracks and base");

      require(editor_.session.new_document().ok && editor_.fields.create_effector(EffectorKind::sound).ok,
          "non-rendering Sound Effector origin fixture");
      const auto sound = *editor_.session.selection().primary;
      canvas_->activate_move_tool();
      editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
      sync(); canvas_->fit_canvas();
      require(editor_.frame.scene().items.empty() &&
          editor_.frame.scene().manipulation_proxies.empty(),
          "Sound origin move does not rely on drawable geometry or proxies");
      const auto sound_before = editor_.session.document();
      const auto sound_history = editor_.session.undo_size();
      for (const auto mode : {CanvasResizeMode::shape, CanvasResizeMode::transform}) {
        editor_.tools.set_canvas_resize_mode(mode); sync();
        handle = canvas_->transform_handle_geometry(9);
        require(handle.has_value(), "Sound origin move handle is available");
        start = handle->center();
        drag(start, start + QPointF(41, 23));
        const auto sound_moved = editor_.session.document();
        require(sound_moved.transform_of(sound)->position != sound_before.transform_of(sound)->position &&
            sound_moved.transform_of(sound)->origin == sound_before.transform_of(sound)->origin &&
            editor_.session.undo_size() == sound_history + 1, "Sound origin handle moves the effector in one transaction");
        const auto shown_origin = transform_point(*sound_moved.world_matrix(sound), sound_moved.transform_of(sound)->origin);
        require((canvas_->transform_handle_geometry(9)->center() - canvas_->view_point_for_world(shown_origin)).manhattanLength() <= 1.0,
            "Sound origin handle follows the moved transform");
        require(editor_.session.undo().ok && editor_.session.document() == sound_before && editor_.session.redo().ok &&
            editor_.session.document() == sound_moved && editor_.session.undo().ok, "Sound origin move undo and redo");
        sync();
        drag(start, start + QPointF(41, 23), Qt::NoModifier, true);
        require(editor_.session.document() == sound_before && editor_.session.undo_size() == sound_history &&
            !editor_.session.transaction_active(), "Escape cancels Sound origin movement");
      }
      std::fprintf(stdout, "Production parent selection, group scope and empty marker gestures passed\n");
    }
