  bool run_primitive001_smoke() {
    // Create › Primitives groups its entries (creation_actions_menus.cpp); separators
    // are not compared. Line Grid is reached through the catalog and search only.
    const QStringList expected{QStringLiteral("Rectangle"), QStringLiteral("Background"),
        QStringLiteral("Circle"), QStringLiteral("Polygon"), QStringLiteral("Star"),
        QStringLiteral("Line"), QStringLiteral("Arrow"), QStringLiteral("Arc"),
        QStringLiteral("Pie"), QStringLiteral("Donut"), QStringLiteral("Capsule"),
        QStringLiteral("Cross"), QStringLiteral("Trapezoid"), QStringLiteral("Parallelogram"),
        QStringLiteral("Heart"), QStringLiteral("Cloud"), QStringLiteral("Speech Bubble"),
        QStringLiteral("Crescent"), QStringLiteral("Teardrop"), QStringLiteral("Gear"),
        QStringLiteral("Tetromino"), QStringLiteral("Spiral"), QStringLiteral("Rose"),
        QStringLiteral("Maurer Rose"), QStringLiteral("Lissajous"), QStringLiteral("Hypocycloid"),
        QStringLiteral("Fractal Curve"), QStringLiteral("Pattern Grid"), QStringLiteral("Barcode"),
        QStringLiteral("QR Code")};
    bool menu_order = false;
    QStringList menu_labels;
    for (auto* menu : findChildren<QMenu*>()) {
      if (menu->title() != QStringLiteral("Primitives")) continue;
      QStringList labels;
      for (auto* action : menu->actions()) {
        if (!action->isSeparator()) labels.push_back(action->text());
      }
      if (labels == expected) menu_order = true;
      else if (menu_labels.isEmpty()) menu_labels = labels;
    }
    if (!menu_order)
      std::fprintf(stderr, "PRIM-001 Primitives menu order detail: %s\n",
                   qPrintable(menu_labels.join(QStringLiteral(", "))));
    // primitive_actions() starts at Circle; Rectangle has its own action.
    const auto primitive_action = [this](vecto::core::PrimitiveKind kind) {
      return creation_actions_->primitive_actions()[static_cast<std::size_t>(kind) - 1];
    };
    bool action_routes = menu_order;
    const auto routed_count_before = editor_.session.document().primitives().size();
    for (auto* action : creation_actions_->primitive_actions()) {
      action_routes &= action != nullptr;
      if (action) action->trigger();
    }
    const auto routed_count = editor_.session.document().primitives().size() - routed_count_before;
    if (routed_count != creation_actions_->primitive_actions().size()) {
      action_routes = false;
      std::fprintf(stderr, "PRIM-001 primitive action routes detail: created=%zu actions=%zu\n",
                   routed_count, creation_actions_->primitive_actions().size());
    }

    const auto alias_routes = [](QString query, vecto::core::CommandId command) {
      return std::ranges::any_of(primitive_search_aliases(), [&](const auto& alias) {
        return alias.first.compare(query, Qt::CaseInsensitive) == 0 &&
               alias.second == command;
      });
    };
    const bool ellipse_alias = alias_routes(
        QStringLiteral("Ellipse"), vecto::core::CommandId::create_circle);
    const bool sector_alias = alias_routes(
        QStringLiteral("Sector"), vecto::core::CommandId::create_pie) &&
        alias_routes(QStringLiteral("Line Grid"),
                     vecto::core::CommandId::create_grid) &&
        alias_routes(QStringLiteral("Tetromino"), vecto::core::CommandId::create_tetromino) &&
        alias_routes(QStringLiteral("Rose Curve"), vecto::core::CommandId::create_rose) &&
        alias_routes(QStringLiteral("Rhodonea"), vecto::core::CommandId::create_rose) &&
        alias_routes(QStringLiteral("Maurer Rose"), vecto::core::CommandId::create_maurer_rose) &&
        alias_routes(QStringLiteral("Lissajous Curve"), vecto::core::CommandId::create_lissajous) &&
        alias_routes(QStringLiteral("Nested Hypocycloid"), vecto::core::CommandId::create_hypocycloid) &&
        alias_routes(QStringLiteral("Fractal Curve"), vecto::core::CommandId::create_fractal_curve) &&
        alias_routes(QStringLiteral("Gosper"), vecto::core::CommandId::create_fractal_curve);

    const auto pointer_count_before = editor_.session.document().primitives().size();
    auto* fractal_action = primitive_action(vecto::core::PrimitiveKind::fractal_curve);
    tool_rail_->shape_menu()->popup(tool_rail_->shape_tool()->mapToGlobal(QPoint(tool_rail_->shape_tool()->width() + 4, 0)));
    QApplication::processEvents();
    const QPointF menu_point = tool_rail_->shape_menu()->actionGeometry(fractal_action).center();
    QMouseEvent menu_press(QEvent::MouseButtonPress, menu_point,
        tool_rail_->shape_menu()->mapToGlobal(menu_point.toPoint()), Qt::LeftButton,
        Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(tool_rail_->shape_menu(), &menu_press);
    QMouseEvent menu_release(QEvent::MouseButtonRelease, menu_point,
        tool_rail_->shape_menu()->mapToGlobal(menu_point.toPoint()), Qt::LeftButton,
        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(tool_rail_->shape_menu(), &menu_release);
    QApplication::processEvents();
    const auto menu_created = editor_.session.document().primitives().size() - pointer_count_before;
    const bool native_menu_pointer = menu_created == 1 &&
        editor_.session.document().primitives().back().kind ==
            vecto::core::PrimitiveKind::fractal_curve;
    if (!native_menu_pointer)
      std::fprintf(stderr, "PRIM-001 shape flyout menu detail: created=%zu last_kind=%u menu_rect_valid=%d\n",
                   menu_created,
                   editor_.session.document().primitives().empty() ? 255u
                       : static_cast<unsigned>(editor_.session.document().primitives().back().kind),
                   tool_rail_->shape_menu()->actionGeometry(fractal_action).isValid());

    const auto catalog_count_before = editor_.session.document().primitives().size();
    const QPointF flyout_arrow{tool_rail_->shape_tool()->width() - 5.0,
                               tool_rail_->shape_tool()->height() * 0.5};
    QMouseEvent flyout_press(QEvent::MouseButtonPress, flyout_arrow,
        tool_rail_->shape_tool()->mapToGlobal(flyout_arrow.toPoint()), Qt::LeftButton,
        Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(tool_rail_->shape_tool(), &flyout_press);
    QMouseEvent flyout_release(QEvent::MouseButtonRelease, flyout_arrow,
        tool_rail_->shape_tool()->mapToGlobal(flyout_arrow.toPoint()), Qt::LeftButton,
        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(tool_rail_->shape_tool(), &flyout_release);
    QApplication::processEvents();
    const bool catalog_opened_from_arrow = tool_rail_->primitive_catalog()->isVisible();
    for (auto* label : tool_rail_->primitive_catalog()->findChildren<QLabel*>())
      action_routes &= !label->text().contains(QStringLiteral("&&"));
    auto* fractal_button = tool_rail_->primitive_catalog()->findChild<QToolButton*>(
        QStringLiteral("Catalog_CreateFractal Curve"));
    if (fractal_button) {
      const QPointF catalog_point = fractal_button->rect().center();
      QMouseEvent catalog_press(QEvent::MouseButtonPress, catalog_point,
          fractal_button->mapToGlobal(catalog_point.toPoint()), Qt::LeftButton,
          Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(fractal_button, &catalog_press);
      QMouseEvent catalog_release(QEvent::MouseButtonRelease, catalog_point,
          fractal_button->mapToGlobal(catalog_point.toPoint()), Qt::LeftButton,
          Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(fractal_button, &catalog_release);
    }
    QApplication::processEvents();
    const bool catalog_tool_armed = canvas_->primitive_tool_active();
    const auto catalog_created =
        editor_.session.document().primitives().size() - catalog_count_before;
    const int catalog_width = tool_rail_->primitive_catalog()->width();
    bool catalog_pointer = catalog_opened_from_arrow && fractal_button &&
        catalog_width <= 400 && catalog_created == 0 && catalog_tool_armed;
    const bool drawing_smoke = run_primitive_creation_smoke();
    if (!native_menu_pointer || !catalog_pointer || !drawing_smoke)
      std::fprintf(stderr,
          "PRIM-001 flyout detail: native_menu=%d catalog_opened=%d fractal_button=%d "
          "catalog_width=%d created=%zu tool_armed=%d drawing_smoke=%d\n",
          native_menu_pointer, catalog_opened_from_arrow, fractal_button != nullptr,
          catalog_width, catalog_created, catalog_tool_armed, drawing_smoke);
    catalog_pointer &= drawing_smoke;

    if (editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::transform_box)
      (void)editor_.tools.activate_or_toggle_move_select();
    // The undo stack keeps EditorCore::history_limit entries; at the limit a new
    // entry drops the oldest, so its size stays put. A commit still advances the
    // history revision.
    const auto history_entry_added = [this](std::size_t undo_before,
                                            std::uint64_t revision_before) {
      const auto expected =
          std::min(undo_before + 1, vecto::core::EditorCore::history_limit);
      return editor_.session.undo_size() == expected &&
          editor_.session.history_revision() > revision_before;
    };
    bool handles = true;
    std::array<bool, static_cast<std::size_t>(vecto::core::PrimitiveKind::grid) + 1> exercised{};
    const auto ids = [&] {
      std::vector<vecto::core::Uuid> result;
      for (const auto& primitive : editor_.session.document().primitives()) {
        const auto index = static_cast<std::size_t>(primitive.kind);
        if (!exercised[index]) { result.push_back(primitive.id); exercised[index] = true; }
      }
      return result;
    }();
    for (const auto& id : ids) {
      const auto* primitive = editor_.session.document().find_primitive(id);
      if (!primitive) { handles = false; continue; }
      const auto kind = primitive->kind;
      // Barcode has no parameter handles (ProductCanvas::primitive_handle_layout);
      // Rectangle's Height and Corner handles have directional checks below.
      const std::size_t count = kind == vecto::core::PrimitiveKind::barcode ? 0 :
          kind == vecto::core::PrimitiveKind::circle ? 2 :
          (kind == vecto::core::PrimitiveKind::arc ||
           kind == vecto::core::PrimitiveKind::pie) ? 3 :
          kind == vecto::core::PrimitiveKind::star ? 5 :
          kind == vecto::core::PrimitiveKind::polygon ? 3 :
          kind == vecto::core::PrimitiveKind::donut ? 2 :
          kind == vecto::core::PrimitiveKind::line ? 1 :
          kind == vecto::core::PrimitiveKind::arrow ? 5 :
          kind == vecto::core::PrimitiveKind::capsule ? 3 :
          kind == vecto::core::PrimitiveKind::cross ? 4 :
          kind == vecto::core::PrimitiveKind::spiral ? 3 :
          kind == vecto::core::PrimitiveKind::gear ? 5 :
          kind == vecto::core::PrimitiveKind::speech_bubble ? 6 :
          kind == vecto::core::PrimitiveKind::heart ? 4 :
          kind == vecto::core::PrimitiveKind::cloud ? 6 :
          kind == vecto::core::PrimitiveKind::crescent ? 3 :
           kind == vecto::core::PrimitiveKind::teardrop ? 4 :
           kind == vecto::core::PrimitiveKind::tetromino ? 2 :
          kind == vecto::core::PrimitiveKind::grid ? 4 :
          kind == vecto::core::PrimitiveKind::pattern_grid ? 3 :
          kind == vecto::core::PrimitiveKind::rose ? 4 :
          kind == vecto::core::PrimitiveKind::maurer_rose ? 4 :
           kind == vecto::core::PrimitiveKind::lissajous ? 5 :
            kind == vecto::core::PrimitiveKind::hypocycloid ? 4 :
            kind == vecto::core::PrimitiveKind::fractal_curve ? 4 :
          (kind == vecto::core::PrimitiveKind::trapezoid ||
           kind == vecto::core::PrimitiveKind::parallelogram) ? 4 : 1;
      for (std::size_t index = 0; index < count; ++index) {
        (void)editor_.session.set_selection(id);
        editor_.tools.set_canvas_widget_mode(
            vecto::core::CanvasWidgetMode::parameter_widgets);
        canvas_->submit_scene(); canvas_->update_overlays(); QApplication::processEvents();
        const auto geometry = canvas_->primitive_parameter_handle_geometry(index);
        auto* spin = canvas_->findChild<QDoubleSpinBox*>(
            QStringLiteral("canvasParameter%1").arg(static_cast<int>(index)));
        if (!geometry || (spin && spin->isVisible())) {
          std::fprintf(stderr,
              "Skia primitive handle unavailable kind=%u index=%zu geometry=%d qt_widget_visible=%d mode=%u\n",
              static_cast<unsigned>(kind), index, geometry.has_value(),
              spin && spin->isVisible(), static_cast<unsigned>(editor_.tools.widget_mode()));
          handles = false; continue;
        }
        const auto value_at = [index](const vecto::core::PrimitiveIntent& value) {
          if (value.kind == vecto::core::PrimitiveKind::qr_code) return value.qr_code.size;
          if (value.kind == vecto::core::PrimitiveKind::rectangle) return value.width;
          if (value.kind == vecto::core::PrimitiveKind::circle)
            return index == 0 ? value.width : value.height;
          if (value.kind == vecto::core::PrimitiveKind::arc ||
              value.kind == vecto::core::PrimitiveKind::pie)
            return index == 0 ? value.radius :
                index == 1 ? value.start_angle : value.sweep_angle;
          if (value.kind == vecto::core::PrimitiveKind::star)
            return index == 0 ? value.radius : index == 1 ? value.inner_radius :
                index == 2 ? value.corner_radius : index == 3
                    ? value.inner_corner_radius : static_cast<double>(value.point_count);
          if (value.kind == vecto::core::PrimitiveKind::polygon)
            return index == 0 ? value.radius : index == 1 ? value.corner_radius
                : static_cast<double>(value.point_count);
          if (value.kind == vecto::core::PrimitiveKind::line)
            return value.width;
          if (value.kind == vecto::core::PrimitiveKind::arrow)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? value.thickness : index == 3 ? value.head_length
                                                       : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::capsule)
            return index == 0 ? value.width : index == 1 ? value.height
                                                     : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::cross)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? value.thickness : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::spiral)
            return index == 0 ? value.radius : index == 1 ? value.inner_radius
                                                     : value.sweep_angle;
          if (value.kind == vecto::core::PrimitiveKind::gear)
            return index == 0 ? value.radius : index == 1 ? value.inner_radius :
                index == 2 ? value.hole_radius : index == 3 ? value.corner_radius
                    : static_cast<double>(value.point_count);
          if (value.kind == vecto::core::PrimitiveKind::trapezoid)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? value.top_width : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::parallelogram)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? value.skew : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::speech_bubble)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? value.corner_radius : index == 3 ? value.skew :
                index == 4 ? value.top_width : index == 5 ? value.start_angle
                                                    : value.head_length;
          if (value.kind == vecto::core::PrimitiveKind::heart)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? value.inner_radius : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::cloud)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? static_cast<double>(value.point_count) :
                index == 3 ? value.inner_radius : index == 4 ? value.corner_radius
                    : static_cast<double>(value.seed);
          if (value.kind == vecto::core::PrimitiveKind::crescent)
            return index == 0 ? value.radius : index == 1 ? value.inner_radius : value.skew;
          if (value.kind == vecto::core::PrimitiveKind::teardrop)
            return index == 0 ? value.width : index == 1 ? value.height :
                index == 2 ? value.skew : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::grid)
            return index == 0 ? vecto::core::primitive_grid_spacing(value).x :
                index == 1 ? vecto::core::primitive_grid_spacing(value).y :
                index == 2 ? static_cast<double>(value.grid_x_segments)
                           : static_cast<double>(value.grid_y_segments);
          if (value.kind == vecto::core::PrimitiveKind::pattern_grid)
            return index == 0 ? value.width : index == 1 ? value.height : value.pattern_grid.rotation;
          if (value.kind == vecto::core::PrimitiveKind::tetromino)
            return index == 0 ? value.size : value.corner_radius;
          if (value.kind == vecto::core::PrimitiveKind::rose)
            return index == 0 ? value.radius : index == 1 ? value.rose_numerator
                : index == 2 ? value.rose_denominator : value.start_angle;
          if (value.kind == vecto::core::PrimitiveKind::maurer_rose)
            return index == 0 ? value.radius : index == 1 ? value.maurer_rose_n
                : index == 2 ? value.maurer_rose_d : value.start_angle;
          if (value.kind == vecto::core::PrimitiveKind::lissajous)
            return index == 0 ? value.width : index == 1 ? value.height
                : index == 2 ? value.lissajous_frequency_x : index == 3
                    ? value.lissajous_frequency_y : value.lissajous_phase;
          if (value.kind == vecto::core::PrimitiveKind::hypocycloid)
            return index == 0 ? value.radius : index == 1 ? value.hypocycloid_cusps
                : index == 2 ? value.hypocycloid_levels : value.hypocycloid_phase;
          if (value.kind == vecto::core::PrimitiveKind::fractal_curve)
            return index == 0 ? value.width : index == 1 ? value.height
                : index == 2 ? value.fractal_order : value.corner_radius;
          return index == 0 ? value.radius : value.inner_radius;
        };
        const auto* before_primitive = editor_.session.document().find_primitive(id);
        if (!before_primitive) return false;
        const double before = value_at(*before_primitive);
        const auto undo_before = editor_.session.undo_size();
        const auto revision_before = editor_.session.history_revision();
        const QPointF start = geometry->center();
        const QPointF target = start +
            (kind == vecto::core::PrimitiveKind::grid && index == 2
                 ? QPointF{50.0, 0.0}
                 : kind == vecto::core::PrimitiveKind::grid && index == 3
                     ? QPointF{0.0, 50.0} : QPointF{7.0, 9.0});
        QMouseEvent press(QEvent::MouseButtonPress, start, canvas_->mapToGlobal(start.toPoint()),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &press);
        QMouseEvent move(QEvent::MouseMove, target, canvas_->mapToGlobal(target.toPoint()),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, target,
                            canvas_->mapToGlobal(target.toPoint()), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &release);
        const auto* changed = editor_.session.document().find_primitive(id);
        if (!changed) { std::fprintf(stderr, "primitive disappeared\n"); return false; }
        const double authoritative = value_at(*changed);
        const bool committed = std::abs(authoritative - before) > 1.0e-6 &&
            history_entry_added(undo_before, revision_before) &&
            !editor_.session.transaction_active();
        const auto undo_after = editor_.session.undo_size();
        const auto revision_after = editor_.session.history_revision();
        const bool undo_redo = editor_.session.undo().ok && editor_.session.redo().ok;
        if (!committed || !undo_redo) std::fprintf(stderr,
            "Skia primitive handle edit failed kind=%u index=%zu before=%.3f actual=%.3f undo=%zu (before %zu, limit %zu) revision=%llu->%llu committed=%d undo_redo=%d transaction=%d\n",
            static_cast<unsigned>(kind), index, before, authoritative,
            undo_after, undo_before, vecto::core::EditorCore::history_limit,
            static_cast<unsigned long long>(revision_before),
            static_cast<unsigned long long>(revision_after), committed, undo_redo,
            editor_.session.transaction_active());
        handles &= committed && undo_redo;
      }
    }
    const auto first_rectangle = std::ranges::find(editor_.session.document().primitives(),
        vecto::core::PrimitiveKind::rectangle, &vecto::core::PrimitiveIntent::kind);
    bool rectangle_handles = first_rectangle != editor_.session.document().primitives().end();
    if (rectangle_handles) {
      const auto rectangle_id = first_rectangle->id;
      for (std::size_t index = 0; index < 3 && rectangle_handles; ++index) {
        (void)editor_.session.set_selection(rectangle_id);
        editor_.tools.set_canvas_widget_mode(
            vecto::core::CanvasWidgetMode::parameter_widgets);
        canvas_->submit_scene(); canvas_->update_overlays(); QApplication::processEvents();
        const auto geometry = canvas_->primitive_parameter_handle_geometry(index);
        const auto* before = editor_.session.document().find_primitive(rectangle_id);
        if (!geometry || !before) { rectangle_handles = false; break; }
        const double before_value = index == 0 ? before->width
            : index == 1 ? before->height : before->corner_radius;
        const auto undo_before = editor_.session.undo_size();
        const auto revision_before = editor_.session.history_revision();
        const QPointF start = geometry->center();
        const QPointF delta = index == 0 ? QPointF{7.0, 0.0}
            : index == 1 ? QPointF{0.0, -7.0} : QPointF{-7.0, 0.0};
        const QPointF target = start + delta;
        QMouseEvent press(QEvent::MouseButtonPress, start,
                          canvas_->mapToGlobal(start.toPoint()), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &press);
        QMouseEvent move(QEvent::MouseMove, target,
                         canvas_->mapToGlobal(target.toPoint()), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, target,
                            canvas_->mapToGlobal(target.toPoint()), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &release);
        const auto* after = editor_.session.document().find_primitive(rectangle_id);
        const double after_value = !after ? before_value : index == 0 ? after->width
            : index == 1 ? after->height : after->corner_radius;
        const bool committed = after && std::abs(after_value - before_value) > 1.0e-6 &&
            history_entry_added(undo_before, revision_before) &&
            !editor_.session.transaction_active();
        if (!committed)
          std::fprintf(stderr, "PRIM-001 rectangle handle detail: index=%zu before=%.3f after=%.3f undo=%zu (before %zu)\n",
                       index, before_value, after_value, editor_.session.undo_size(), undo_before);
        rectangle_handles &= committed && editor_.session.undo().ok && editor_.session.redo().ok;
      }
    }
    bool nested_rectangle_handles = rectangle_handles;
    if (nested_rectangle_handles) {
      const auto rectangle_id = std::ranges::find(editor_.session.document().primitives(),
          vecto::core::PrimitiveKind::rectangle, &vecto::core::PrimitiveIntent::kind)->id;
      nested_rectangle_handles = editor_.session.set_selection(rectangle_id).ok &&
          editor_.creation.create_bend(vecto::core::CreationMode::parent).ok &&
          editor_.properties.set_properties({{std::string(vecto::core::kBendStrength), 55.0}},
                                 "Bend Rectangle Handle Regression").ok &&
          editor_.session.set_selection(rectangle_id).ok &&
          editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::transform_box;
      editor_.tools.set_canvas_widget_mode(
          vecto::core::CanvasWidgetMode::parameter_widgets);
      canvas_->submit_scene(); canvas_->update_overlays(); QApplication::processEvents();
      const QRect visible = canvas_->selection_overlay().selection_geometry().adjusted(
          -16, -16, 16, 16);
      for (std::size_t index = 0; index < 3 && nested_rectangle_handles; ++index) {
        const auto geometry = canvas_->primitive_parameter_handle_geometry(index);
        nested_rectangle_handles &= geometry && visible.contains(geometry->center());
      }
      const auto width_handle = canvas_->primitive_parameter_handle_geometry(0);
      const auto* before = editor_.session.document().find_primitive(rectangle_id);
      if (nested_rectangle_handles && width_handle && before) {
        const double width_before = before->width;
        const auto undo_before = editor_.session.undo_size();
        const auto revision_before = editor_.session.history_revision();
        const QPointF start = width_handle->center();
        const QPointF target = start + QPointF{7.0, 0.0};
        QMouseEvent press(QEvent::MouseButtonPress, start,
                          canvas_->mapToGlobal(start.toPoint()), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &press);
        QMouseEvent move(QEvent::MouseMove, target,
                         canvas_->mapToGlobal(target.toPoint()), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, target,
                            canvas_->mapToGlobal(target.toPoint()), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &release);
        const auto* after = editor_.session.document().find_primitive(rectangle_id);
        nested_rectangle_handles &= after && after->width > width_before &&
            after->width - width_before < 100.0 &&
            history_entry_added(undo_before, revision_before) &&
            editor_.session.undo().ok && editor_.session.redo().ok;
      } else {
        nested_rectangle_handles = false;
      }
    }
    bool nested_trim_heart_handles = false;
    int nested_trim_heart_geometry_count{};
    bool nested_trim_heart_drag{};
    bool nested_trim_heart_proxy{};
    bool nested_trim_heart_parameter_mode{};
    const auto heart = std::ranges::find(
        editor_.session.document().primitives(), vecto::core::PrimitiveKind::heart,
        &vecto::core::PrimitiveIntent::kind);
    if (heart != editor_.session.document().primitives().end()) {
      const auto heart_id = heart->id;
      nested_trim_heart_handles = editor_.session.set_selection(heart_id).ok &&
          editor_.creation.create_generate(vecto::core::GenerateModifierKind::trim,
                                  vecto::core::CreationMode::parent).ok &&
          editor_.session.set_selection(heart_id).ok &&
          editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::transform_box;
      editor_.tools.set_canvas_widget_mode(
          vecto::core::CanvasWidgetMode::parameter_widgets);
      nested_trim_heart_parameter_mode =
          editor_.tools.widget_mode() == vecto::core::CanvasWidgetMode::parameter_widgets;
      nested_trim_heart_proxy = std::ranges::find(
          editor_.frame.scene().manipulation_proxies, heart_id,
          &vecto::core::ManipulationProxy::owner) !=
          editor_.frame.scene().manipulation_proxies.end();
      canvas_->submit_scene(); canvas_->update_overlays(); QApplication::processEvents();
      for (std::size_t index = 0; index < 4; ++index)
        nested_trim_heart_geometry_count +=
            canvas_->primitive_parameter_handle_geometry(index).has_value() ? 1 : 0;
      nested_trim_heart_handles &= nested_trim_heart_geometry_count == 4;
      const auto width_handle = canvas_->primitive_parameter_handle_geometry(0);
      const auto* before = editor_.session.document().find_primitive(heart_id);
      if (nested_trim_heart_handles && width_handle && before) {
        const double width_before = before->width;
        const QPointF start = width_handle->center();
        const QPointF target = start + QPointF{9.0, 0.0};
        QMouseEvent press(QEvent::MouseButtonPress, start,
                          canvas_->mapToGlobal(start.toPoint()), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &press);
        QMouseEvent move(QEvent::MouseMove, target,
                         canvas_->mapToGlobal(target.toPoint()), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, target,
                            canvas_->mapToGlobal(target.toPoint()), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &release);
        QApplication::processEvents();
        const auto* after = editor_.session.document().find_primitive(heart_id);
        nested_trim_heart_drag = after &&
            std::abs(after->width - width_before) > 1.0e-6;
        nested_trim_heart_handles &= nested_trim_heart_drag;
      } else {
        nested_trim_heart_handles = false;
      }
    }
    // The object panel keeps one hidden page per property schema
    // (ObjectPropertiesControls::refresh in slice001_controls.cpp), so several
    // widgets share each Object_ name. Only the shown page reflects the current
    // selection; a hidden page's field still holds an earlier object's value.
    const auto shown_in_object_page = [](const QWidget* widget) {
      for (auto* current = widget; current; current = current->parentWidget()) {
        if (current->isHidden()) return false;
        if (current->property("objectPanelType").isValid()) return true;
      }
      return true;
    };
    const auto object_widget = [this, shown_in_object_page](std::string_view property) {
      const auto name = QStringLiteral("Object_") +
          QString::fromUtf8(property.data(), static_cast<qsizetype>(property.size()));
      for (auto* widget : findChildren<QWidget*>(name))
        if (shown_in_object_page(widget)) return widget;
      return static_cast<QWidget*>(nullptr);
    };
    const auto inspector_field = [object_widget](std::string_view property) {
      return qobject_cast<QDoubleSpinBox*>(object_widget(property));
    };
    // Range and widget-type checks hold on every cached page, shown or not.
    const auto scrub_field = [this](std::string_view property) {
      auto* field = findChild<QDoubleSpinBox*>(
          QStringLiteral("Object_") + QString::fromStdString(std::string(property)));
      return field && field->property("scrubbableNumeric").toBool();
    };
    // Shared scrub fields keep ten internal decimals; the shown precision is separate.
    const auto display_decimals = [](QDoubleSpinBox* field) {
      if (field && field->property("scrubbableNumeric").toBool())
        return static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(field)->displayDecimals();
      return field ? field->decimals() : -1;
    };
    auto* points_field = findChild<QDoubleSpinBox*>(
        QStringLiteral("Object_") + QString::fromStdString(
            std::string(vecto::core::kPrimitivePointCount)));
    bool arrow_double_sided = false;
    const auto arrow = std::ranges::find(editor_.session.document().primitives(),
        vecto::core::PrimitiveKind::arrow, &vecto::core::PrimitiveIntent::kind);
    if (arrow != editor_.session.document().primitives().end()) {
      const auto arrow_id = arrow->id;
      (void)editor_.session.set_selection(arrow_id);
      sync_panels();
      auto* check = findChild<QCheckBox*>(QStringLiteral("Object_primitive.double_sided"));
      // Toggle from whatever state the arrow is in; one click is one history entry.
      const bool double_before =
          editor_.session.document().find_primitive(arrow_id)->double_sided;
      const int state_before = check ? static_cast<int>(check->checkState()) : -1;
      const auto undo_before = editor_.session.undo_size();
      const auto revision_before = editor_.session.history_revision();
      if (check) check->click();
      const auto* edited = editor_.session.document().find_primitive(arrow_id);
      const bool edited_double = edited && edited->double_sided != double_before;
      const bool one_undo = history_entry_added(undo_before, revision_before);
      const bool undo_ok = one_undo && editor_.session.undo().ok &&
          editor_.session.document().find_primitive(arrow_id)->double_sided == double_before;
      const bool redo_ok = undo_ok && editor_.session.redo().ok &&
          editor_.session.document().find_primitive(arrow_id)->double_sided != double_before;
      arrow_double_sided = edited_double && one_undo && undo_ok && redo_ok;
      if (!arrow_double_sided)
        std::fprintf(stderr, "Arrow checkbox smoke detail: found=%d state=%d double_before=%d edited=%d undo=%d undo_ok=%d redo=%d\n",
                     check != nullptr, state_before, double_before,
                     edited_double, one_undo, undo_ok, redo_ok);
    }
    bool organic_scrub_fields = true;
    for (const auto& primitive : editor_.session.document().primitives()) {
      if (primitive.kind < vecto::core::PrimitiveKind::speech_bubble) continue;
      (void)editor_.session.set_selection(primitive.id);
      sync_panels();
      std::vector<std::string_view> properties;
      switch (primitive.kind) {
        case vecto::core::PrimitiveKind::speech_bubble:
          properties = {vecto::core::kPrimitiveWidth, vecto::core::kPrimitiveHeight,
              vecto::core::kPrimitiveCornerRadius, vecto::core::kPrimitiveSkew,
              vecto::core::kPrimitiveTopWidth, vecto::core::kPrimitiveStartAngle,
              vecto::core::kPrimitiveHeadLength}; break;
        case vecto::core::PrimitiveKind::heart:
          properties = {vecto::core::kPrimitiveWidth, vecto::core::kPrimitiveHeight,
              vecto::core::kPrimitiveInnerRadius,
              vecto::core::kPrimitiveCornerRadius}; break;
        case vecto::core::PrimitiveKind::cloud:
          properties = {vecto::core::kPrimitiveWidth, vecto::core::kPrimitiveHeight,
              vecto::core::kPrimitivePointCount, vecto::core::kPrimitiveInnerRadius,
              vecto::core::kPrimitiveCornerRadius, vecto::core::kPrimitiveSeed}; break;
        case vecto::core::PrimitiveKind::crescent:
          properties = {vecto::core::kPrimitiveRadius,
              vecto::core::kPrimitiveInnerRadius, vecto::core::kPrimitiveSkew}; break;
        case vecto::core::PrimitiveKind::teardrop:
          properties = {vecto::core::kPrimitiveWidth, vecto::core::kPrimitiveHeight,
              vecto::core::kPrimitiveSkew, vecto::core::kPrimitiveCornerRadius}; break;
        default: break;
      }
      for (const auto property : properties) organic_scrub_fields &= scrub_field(property);
    }
    auto* seed_base = findChild<QDoubleSpinBox*>(QStringLiteral("Object_") +
        QString::fromStdString(std::string(vecto::core::kPrimitiveSeed)));
    auto* seed_field = seed_base && seed_base->property("scrubbableNumeric").toBool()
        ? static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(seed_base) : nullptr;
    const bool scrub_fields = scrub_field(vecto::core::kPrimitivePointCount) &&
        scrub_field(vecto::core::kPrimitiveCornerRadius) &&
        scrub_field(vecto::core::kPrimitiveInnerCornerRadius) && points_field &&
        points_field->minimum() == 3.0 && points_field->maximum() == 1024.0 &&
        organic_scrub_fields && seed_field && seed_field->displayDecimals() == 0 &&
        seed_field->maximum() == 4294967295.0;
    const auto alt_key = [](QWidget* field) {
      const QPointF point = field->rect().center();
      QMouseEvent press(QEvent::MouseButtonPress, point, field->mapToGlobal(point.toPoint()),
          Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
      QApplication::sendEvent(field, &press);
      QMouseEvent release(QEvent::MouseButtonRelease, point, field->mapToGlobal(point.toPoint()),
          Qt::LeftButton, Qt::NoButton, Qt::AltModifier);
      QApplication::sendEvent(field, &release);
    };
    // Alt-click on the inspector field keys the property at the current frame.
    const auto alt_key_property = [&](const char* shape, const vecto::core::Uuid& id,
                                      std::string_view property) {
      auto* field = inspector_field(property);
      const bool scrubbable = field && scrub_field(property);
      if (field) alt_key(field);
      const bool track =
          editor_.session.document().find_base_animation_track(id, property) != nullptr;
      if (!scrubbable || !track)
        std::fprintf(stderr, "PRIM-001 %s Alt-key detail: property=%.*s field=%d scrubbable=%d track=%d\n",
                     shape, static_cast<int>(property.size()), property.data(),
                     field != nullptr, scrubbable, track);
      return scrubbable && track;
    };
    // The floating canvas field for parameter handle `index` uses the shared scrub field.
    const auto canvas_field_scrubbable = [this](const char* shape, std::size_t index) {
      auto* field = canvas_->findChild<QDoubleSpinBox*>(
          QStringLiteral("canvasParameter%1").arg(static_cast<int>(index)));
      const bool scrubbable = field && field->property("scrubbableNumeric").toBool();
      if (!scrubbable)
        std::fprintf(stderr, "PRIM-001 %s canvas field detail: index=%zu field=%d scrubbable=0\n",
                     shape, index, field != nullptr);
      return scrubbable;
    };
    // Types a number into a shared scrub field and presses Return. F2 opens the field's
    // text first, as a click does. A synthetic key press goes through the window's
    // shortcut map before the field (QApplication::notify), and a closed field's
    // read-only text does not claim plain keys there, so a value starting with 4, 5
    // or 6 ran the View rotation shortcuts (view_rotation_menu.cpp) instead of typing.
    // Returns whether the field's text was open for typing.
    const auto type_number = [](QDoubleSpinBox* field, double value) {
      field->setFocus();
      QKeyEvent open(QEvent::KeyPress, Qt::Key_F2, Qt::NoModifier);
      QApplication::sendEvent(field, &open);
      // F2 opens typing through a zero-delay queued call (activateTypingSoon).
      QApplication::sendPostedEvents(field, QEvent::MetaCall);
      auto* scrub = field->property("scrubbableNumeric").toBool()
          ? static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(field) : nullptr;
      if (scrub && !scrub->typingActive()) QApplication::processEvents();
      const bool opened = scrub && scrub->typingActive();
      QKeyEvent text(QEvent::KeyPress, 0, Qt::NoModifier, QString::number(value));
      QApplication::sendEvent(field, &text);
      QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QApplication::sendEvent(field, &enter);
      return opened;
    };
    // Types a value into the inspector field as a user would. A count field must
    // span 1..count_maximum with no decimals.
    const auto type_keyed_value = [&](const char* shape, std::string_view property,
                                      double value, double count_maximum) {
      auto* field = inspector_field(property);
      if (!field) {
        std::fprintf(stderr, "PRIM-001 %s typed key detail: property=%.*s field=0\n",
                     shape, static_cast<int>(property.size()), property.data());
        return false;
      }
      const double minimum = field->minimum();
      const double maximum = field->maximum();
      const int decimals = display_decimals(field);
      const bool range = count_maximum <= 0.0 ||
          (minimum == 1.0 && maximum == count_maximum && decimals == 0);
      const bool opened = type_number(field, value);
      sync_panels();
      // A panel sync may rebuild the inspector; read the field that is shown now.
      field = inspector_field(property);
      const double shown = field ? field->value() : -1.0;
      const QString state = field ? field->property("animationState").toString() : QString();
      const bool typed = field && shown == value &&
          state == QStringLiteral("key on current frame");
      if (!range || !typed) {
        const auto same_name = findChildren<QDoubleSpinBox*>(QStringLiteral("Object_") +
            QString::fromUtf8(property.data(), static_cast<qsizetype>(property.size())));
        std::fprintf(stderr,
            "PRIM-001 %s typed key detail: property=%.*s typed=%g shown=%g state='%s' "
            "range=%g..%g decimals=%d text='%s' same_name_fields=%lld opened=%d\n",
            shape, static_cast<int>(property.size()), property.data(), value, shown,
            qPrintable(state), minimum, maximum, decimals,
            field ? qPrintable(field->text()) : "", static_cast<long long>(same_name.size()),
            opened);
      }
      return range && typed;
    };
    bool rose_controls = editor_.creation.create_rose().ok;
    const auto rose_id = *editor_.session.selection().primary;
    const auto rose_base = *editor_.session.document().find_primitive(rose_id);
    (void)editor_.timeline.set_current_frame(0);
    sync_panels();
    const std::array rose_properties{vecto::core::kPrimitiveRadius,
        vecto::core::kPrimitiveRoseNumerator, vecto::core::kPrimitiveRoseDenominator,
        vecto::core::kPrimitiveStartAngle};
    for (const auto property : rose_properties)
      rose_controls &= alt_key_property("Rose", rose_id, property);
    (void)editor_.timeline.set_current_frame(10);
    sync_panels();
    const std::array rose_values{150.0, 7.0, 3.0, 45.0};
    for (std::size_t index = 0; index < rose_properties.size(); ++index) {
      const bool count = index == 1 || index == 2;
      rose_controls &= type_keyed_value("Rose", rose_properties[index], rose_values[index],
                                        count ? 64.0 : 0.0);
    }
    const auto* rose_shown = editor_.session.displayed_document().find_primitive(rose_id);
    const bool rose_base_kept = *editor_.session.document().find_primitive(rose_id) == rose_base;
    const bool rose_sampled = rose_shown->radius == 150 && rose_shown->rose_numerator == 7 &&
        rose_shown->rose_denominator == 3 && rose_shown->start_angle == 45;
    if (!rose_base_kept || !rose_sampled || editor_.session.transaction_active())
      std::fprintf(stderr, "PRIM-001 Rose sampled detail: base_kept=%d radius=%g p=%g q=%g start=%g transaction=%d\n",
                   rose_base_kept, rose_shown->radius,
                   static_cast<double>(rose_shown->rose_numerator),
                   static_cast<double>(rose_shown->rose_denominator), rose_shown->start_angle,
                   editor_.session.transaction_active());
    rose_controls &= rose_base_kept && rose_sampled && !editor_.session.transaction_active();
    bool maurer_controls = editor_.creation.create_maurer_rose().ok;
    const auto maurer_id = *editor_.session.selection().primary;
    const auto maurer_base = *editor_.session.document().find_primitive(maurer_id);
    (void)editor_.timeline.set_current_frame(0);
    sync_panels();
    const std::array maurer_properties{vecto::core::kPrimitiveRadius,
        vecto::core::kPrimitiveMaurerRoseN, vecto::core::kPrimitiveMaurerRoseD,
        vecto::core::kPrimitiveStartAngle};
    for (std::size_t index = 0; index < maurer_properties.size(); ++index) {
      maurer_controls &= canvas_field_scrubbable("Maurer Rose", index);
      maurer_controls &= alt_key_property("Maurer Rose", maurer_id, maurer_properties[index]);
    }
    (void)editor_.timeline.set_current_frame(10);
    sync_panels();
    const std::array maurer_values{150.0, 6.0, 71.0, 45.0};
    for (std::size_t index = 0; index < maurer_properties.size(); ++index) {
      const bool count = index == 1 || index == 2;
      maurer_controls &= type_keyed_value("Maurer Rose", maurer_properties[index],
                                          maurer_values[index], count ? 360.0 : 0.0);
    }
    const auto* maurer_shown = editor_.session.displayed_document().find_primitive(maurer_id);
    const bool maurer_base_kept =
        *editor_.session.document().find_primitive(maurer_id) == maurer_base;
    const bool maurer_sampled = maurer_shown->radius == 150 && maurer_shown->maurer_rose_n == 6 &&
        maurer_shown->maurer_rose_d == 71 && maurer_shown->start_angle == 45;
    if (!maurer_base_kept || !maurer_sampled || editor_.session.transaction_active())
      std::fprintf(stderr, "PRIM-001 Maurer Rose sampled detail: base_kept=%d radius=%g n=%g d=%g start=%g transaction=%d\n",
                   maurer_base_kept, maurer_shown->radius,
                   static_cast<double>(maurer_shown->maurer_rose_n),
                   static_cast<double>(maurer_shown->maurer_rose_d), maurer_shown->start_angle,
                   editor_.session.transaction_active());
    maurer_controls &= maurer_base_kept && maurer_sampled && !editor_.session.transaction_active();
    bool lissajous_controls = editor_.creation.create_lissajous().ok;
    const auto lissajous_id = *editor_.session.selection().primary;
    const auto lissajous_base = *editor_.session.document().find_primitive(lissajous_id);
    (void)editor_.timeline.set_current_frame(0);
    sync_panels();
    const std::array lissajous_properties{vecto::core::kPrimitiveWidth, vecto::core::kPrimitiveHeight,
        vecto::core::kPrimitiveLissajousFrequencyX, vecto::core::kPrimitiveLissajousFrequencyY,
        vecto::core::kPrimitiveLissajousPhase};
    for (std::size_t index = 0; index < lissajous_properties.size(); ++index) {
      lissajous_controls &= canvas_field_scrubbable("Lissajous", index);
      lissajous_controls &= alt_key_property("Lissajous", lissajous_id, lissajous_properties[index]);
    }
    (void)editor_.timeline.set_current_frame(10);
    sync_panels();
    const std::array lissajous_values{300.0, 180.0, 5.0, 3.0, 45.0};
    for (std::size_t index = 0; index < lissajous_properties.size(); ++index) {
      const bool count = index == 2 || index == 3;
      lissajous_controls &= type_keyed_value("Lissajous", lissajous_properties[index],
                                             lissajous_values[index], count ? 64.0 : 0.0);
    }
    const auto* lissajous_shown = editor_.session.displayed_document().find_primitive(lissajous_id);
    const bool lissajous_base_kept =
        *editor_.session.document().find_primitive(lissajous_id) == lissajous_base;
    const bool lissajous_sampled = lissajous_shown->width == 300 && lissajous_shown->height == 180 &&
        lissajous_shown->lissajous_frequency_x == 5 && lissajous_shown->lissajous_frequency_y == 3 &&
        lissajous_shown->lissajous_phase == 45;
    if (!lissajous_base_kept || !lissajous_sampled || editor_.session.transaction_active())
      std::fprintf(stderr, "PRIM-001 Lissajous sampled detail: base_kept=%d width=%g height=%g x=%g y=%g phase=%g transaction=%d\n",
                   lissajous_base_kept, lissajous_shown->width, lissajous_shown->height,
                   static_cast<double>(lissajous_shown->lissajous_frequency_x),
                   static_cast<double>(lissajous_shown->lissajous_frequency_y),
                   lissajous_shown->lissajous_phase, editor_.session.transaction_active());
    lissajous_controls &= lissajous_base_kept && lissajous_sampled &&
        !editor_.session.transaction_active();
    bool tetromino_controls = false;
    bool hypocycloid_controls = editor_.creation.create_hypocycloid().ok;
    const auto hypocycloid_id = *editor_.session.selection().primary;
    (void)editor_.timeline.set_current_frame(0);
    sync_panels();
    const std::array hypocycloid_properties{vecto::core::kPrimitiveRadius,
        vecto::core::kPrimitiveHypocycloidCusps, vecto::core::kPrimitiveHypocycloidLevels,
        vecto::core::kPrimitiveHypocycloidPhase};
    for (std::size_t index = 0; index < hypocycloid_properties.size(); ++index) {
      const auto property = hypocycloid_properties[index];
      auto* field = findChild<QDoubleSpinBox*>(QStringLiteral("Object_") +
          QString::fromUtf8(property.data(), static_cast<int>(property.size())));
      auto* canvas_field = canvas_->findChild<QDoubleSpinBox*>(
          QStringLiteral("canvasParameter%1").arg(static_cast<int>(index)));
      hypocycloid_controls &= field && scrub_field(property) && canvas_field &&
          canvas_field->property("scrubbableNumeric").toBool();
      if (field) alt_key(field);
      hypocycloid_controls &= editor_.session.document().find_base_animation_track(hypocycloid_id, property) != nullptr;
    }
    const auto tetromino = std::ranges::find(editor_.session.document().primitives(),
        vecto::core::PrimitiveKind::tetromino, &vecto::core::PrimitiveIntent::kind);
    if (tetromino != editor_.session.document().primitives().end()) {
      const auto id = tetromino->id;
      (void)editor_.session.set_selection(id);
      (void)editor_.timeline.set_current_frame(0);
      sync_panels();
      auto* shape = findChild<QComboBox*>(QStringLiteral("Object_primitive.tetromino.shape"));
      auto* size = findChild<QDoubleSpinBox*>(QStringLiteral("Object_primitive.size"));
      auto* rounding = findChild<QDoubleSpinBox*>(QStringLiteral("Object_primitive.corner_radius"));
      const QStringList labels{QStringLiteral("I"), QStringLiteral("O"), QStringLiteral("T"),
          QStringLiteral("S"), QStringLiteral("Z"), QStringLiteral("J"), QStringLiteral("L")};
      QStringList actual;
      if (shape) for (int index = 0; index < shape->count(); ++index)
        actual.push_back(shape->itemText(index));
      tetromino_controls = shape && size && rounding && actual == labels &&
          scrub_field(vecto::core::kPrimitiveSize) && scrub_field(vecto::core::kPrimitiveCornerRadius);
      if (!tetromino_controls)
        std::fprintf(stderr, "PRIM-001 Tetromino controls detail: shape=%d size=%d rounding=%d labels='%s'\n",
                     shape != nullptr, size != nullptr, rounding != nullptr,
                     qPrintable(actual.join(QStringLiteral(","))));
      // A panel sync may rebuild the inspector; look the controls up again after each.
      const auto refind = [&] {
        shape = findChild<QComboBox*>(QStringLiteral("Object_primitive.tetromino.shape"));
        size = findChild<QDoubleSpinBox*>(QStringLiteral("Object_primitive.size"));
        rounding = findChild<QDoubleSpinBox*>(QStringLiteral("Object_primitive.corner_radius"));
        return shape && size && rounding;
      };
      if (tetromino_controls) {
        const auto undo_before = editor_.session.undo_size();
        const auto revision_before = editor_.session.history_revision();
        const int shape_before = shape->currentIndex();
        shape->setCurrentIndex(6);
        const bool shape_edit = editor_.session.document().find_primitive(id)->tetromino_shape ==
            vecto::core::TetrominoShape::l && history_entry_added(undo_before, revision_before);
        sync_panels();
        const bool shown_after_edit = refind();
        const auto base = *editor_.session.document().find_primitive(id);
        if (shown_after_edit) {
          alt_key(shape);
          alt_key(size);
          alt_key(rounding);
        }
        const auto& document = editor_.session.document();
        const bool tracks =
            document.find_base_animation_track(id, vecto::core::kPrimitiveTetrominoShape) &&
            document.find_base_animation_track(id, vecto::core::kPrimitiveSize) &&
            document.find_base_animation_track(id, vecto::core::kPrimitiveCornerRadius);
        (void)editor_.timeline.set_current_frame(10);
        sync_panels();
        bool keyed_edit = refind();
        if (keyed_edit) {
          shape->setCurrentIndex(1);
          size->setValue(96.0);
          QMetaObject::invokeMethod(size, "editingFinished", Qt::DirectConnection);
          rounding->setValue(6.0);
          QMetaObject::invokeMethod(rounding, "editingFinished", Qt::DirectConnection);
          sync_panels();
          keyed_edit = refind();
        }
        const auto* authored = editor_.session.document().find_primitive(id);
        const auto* sampled = editor_.session.displayed_document().find_primitive(id);
        const bool sampled_only = authored->size == base.size &&
            authored->tetromino_shape == base.tetromino_shape &&
            authored->corner_radius == base.corner_radius && sampled->size == 96.0 &&
            sampled->tetromino_shape == vecto::core::TetrominoShape::o &&
            sampled->corner_radius == 6.0 && !editor_.session.transaction_active();
        bool key_states = keyed_edit;
        if (keyed_edit) {
          for (auto* field : {static_cast<QWidget*>(shape), static_cast<QWidget*>(size),
                              static_cast<QWidget*>(rounding)})
            key_states &= field->property("animationState").toString() ==
                QStringLiteral("key on current frame");
        }
        (void)editor_.timeline.set_current_frame(5);
        sync_panels();
        const bool between = refind() && shape->currentIndex() == 6 &&
            shape->property("animationState").toString() ==
                QStringLiteral("animated; no key on current frame");
        tetromino_controls = shape_edit && shown_after_edit && tracks && keyed_edit &&
            sampled_only && key_states && between;
        if (!tetromino_controls)
          std::fprintf(stderr,
              "PRIM-001 Tetromino keying detail: shape_before=%d shape_edit=%d undo=%zu (before %zu) "
              "tracks=%d keyed_edit=%d sampled_only=%d sampled_size=%g sampled_rounding=%g "
              "key_states=%d between=%d\n",
              shape_before, shape_edit, editor_.session.undo_size(), undo_before, tracks,
              keyed_edit, sampled_only, sampled->size, sampled->corner_radius, key_states,
              between);
      }
    }
#include "primitive_fractal_ui_scenario.inc"
    // Releasing a held flyout on a catalog entry arms that drawing tool and makes it
    // the rail default (ToolRail activate_shape); it creates nothing by itself.
    canvas_->activate_move_tool();
    const auto hold_count_before = editor_.session.document().primitives().size();
    const QPointF hold_point{tool_rail_->shape_tool()->width() * 0.45,
                             tool_rail_->shape_tool()->height() * 0.5};
    QMouseEvent hold_press(QEvent::MouseButtonPress, hold_point,
        tool_rail_->shape_tool()->mapToGlobal(hold_point.toPoint()), Qt::LeftButton,
        Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(tool_rail_->shape_tool(), &hold_press);
    QEventLoop hold_wait;
    QTimer::singleShot(180, &hold_wait, &QEventLoop::quit);
    hold_wait.exec();
    auto* cross_button = tool_rail_->primitive_catalog()->findChild<QToolButton*>(
        QStringLiteral("Catalog_CreateCross"));
    const bool hold_opened = tool_rail_->primitive_catalog()->isVisible() && cross_button;
    if (cross_button) {
      const QPointF release_point = cross_button->rect().center();
      QMouseEvent hold_release(QEvent::MouseButtonRelease, release_point,
          cross_button->mapToGlobal(release_point.toPoint()), Qt::LeftButton,
          Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(cross_button, &hold_release);
      QApplication::processEvents();
    }
    const auto hold_created = editor_.session.document().primitives().size() - hold_count_before;
    const bool hold_armed = canvas_->primitive_tool_active();
    const bool hold_default = tool_rail_->shape_tool()->defaultAction() ==
        primitive_action(vecto::core::PrimitiveKind::cross);
    const bool catalog_hold_release = hold_opened && hold_created == 0 && hold_armed &&
        hold_default;
    if (!catalog_hold_release)
      std::fprintf(stderr, "PRIM-001 flyout hold detail: opened=%d created=%zu armed=%d cross_default=%d\n",
                   hold_opened, hold_created, hold_armed, hold_default);
    canvas_->submit_scene();
    sync_panels();
    if (!(action_routes && ellipse_alias && sector_alias && native_menu_pointer &&
          catalog_pointer && catalog_hold_release && handles && rectangle_handles &&
          nested_rectangle_handles && nested_trim_heart_handles &&
          arrow_double_sided && scrub_fields && tetromino_controls && rose_controls && maurer_controls && lissajous_controls && hypocycloid_controls))
      std::fprintf(stderr, "PRIM-001 desktop smoke failed: menu=%d ellipse=%d sector=%d native_menu=%d catalog=%d hold_release=%d handles=%d rectangle_handles=%d nested_rectangle_handles=%d trim_heart_handles=%d arrow_double=%d scrub_fields=%d tetromino=%d rose=%d maurer=%d lissajous=%d hypocycloid=%d\n",
                   action_routes, ellipse_alias, sector_alias, native_menu_pointer,
                   catalog_pointer, catalog_hold_release, handles, rectangle_handles,
                   nested_rectangle_handles, nested_trim_heart_handles,
                   arrow_double_sided, scrub_fields, tetromino_controls, rose_controls, maurer_controls, lissajous_controls, hypocycloid_controls);
    if (!nested_trim_heart_handles)
      std::fprintf(stderr, "Trim Heart widget detail: geometry=%d drag=%d proxy=%d parameter_mode=%d final_mode=%u\n",
                   nested_trim_heart_geometry_count, nested_trim_heart_drag,
                   nested_trim_heart_proxy, nested_trim_heart_parameter_mode,
                   static_cast<unsigned>(editor_.tools.widget_mode()));
    return action_routes && ellipse_alias && sector_alias && native_menu_pointer &&
        catalog_pointer && catalog_hold_release && handles && rectangle_handles &&
        nested_rectangle_handles && nested_trim_heart_handles &&
        arrow_double_sided && scrub_fields && tetromino_controls && rose_controls && maurer_controls && lissajous_controls && hypocycloid_controls && fractal_controls;
  }
