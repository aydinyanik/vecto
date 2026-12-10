  void run_point_selection_tag_smoke(const QString& output) {
    using namespace vecto::core;
    const auto fail = [&](const char* message) {
      std::fprintf(stderr, "Point Selection Tag UI: %s\n", message);
      QApplication::exit(1);
    };
    // A missing active tag fails the smoke by name instead of dereferencing null; the
    // check that follows still names the step.
    const auto active_tag = [&]() -> const auto& {
      using Tag = std::remove_cvref_t<decltype(*editor_.point_tags.active_point_selection_tag())>;
      static const Tag missing{};
      if (const auto* tag = editor_.point_tags.active_point_selection_tag()) return *tag;
      fail("no active Point Selection tag");
      return missing;
    };
    QDir().mkpath(output);
    // Keep external desktop captures confined to this test window even if an
    // unrelated application opens while the deterministic checks are running.
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE);
    raise(); activateWindow();
    workspace_.timeline_expanded = false;
    workspace_.object_manager_height = 300;
    resize(1920, 1080); apply_layout();
    Document document = Document::make_new();
    PathContourIntent contour{make_uuid_v7()};
    const std::array<Point, 4> positions{{{180, 200}, {400, 200}, {400, 420}, {180, 420}}};
    std::vector<Uuid> ids;
    for (const auto point : positions) {
      ids.push_back(make_uuid_v7());
      contour.anchors.push_back({ids.back(), point});
      if (ids.size() > 1) contour.segments.push_back(make_uuid_v7());
    }
    const auto owner = document.create_path({document.artboard().id, {}, 0}, {}, {contour});
    const auto fixture = std::filesystem::path(output.toStdWString()) / "fixture.vecto";
    if (!DocumentCodec::write_atomic(fixture, document).ok || !editor_.session.open(fixture).ok)
      return fail("fixture open");
    (void)editor_.session.set_selection(owner);
    canvas_->activate_node_tool(); sync_panels();
    const auto mouse = [&](QWidget* widget, QEvent::Type type, QPointF point,
                           Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
      QMouseEvent event(type, point, widget->mapToGlobal(point.toPoint()),
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, modifiers);
      QApplication::sendEvent(widget, &event);
    };
    const auto click = [&](QWidget* widget, QPointF point,
                           Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
      mouse(widget, QEvent::MouseButtonPress, point, modifiers);
      mouse(widget, QEvent::MouseButtonRelease, point, modifiers);
    };
    const auto key = [&](QWidget* widget, int code, Qt::KeyboardModifiers mods = Qt::NoModifier,
                         QString text = {}) {
      QKeyEvent press(QEvent::KeyPress, code, mods, text);
      QApplication::sendEvent(widget, &press);
      QKeyEvent release(QEvent::KeyRelease, code, mods, text);
      QApplication::sendEvent(widget, &release);
    };
    const auto button = [&](const char* name) {
      return attributes_panel_->point_tag_controls()->findChild<QPushButton*>(QString::fromLatin1(name));
    };
    const auto press_button = [&](const char* name) {
      auto* control = button(name);
      if (!control || !control->isEnabled()) return false;
      attributes_panel_->point_tag_scroll()->ensureWidgetVisible(control);
      QApplication::processEvents();
      if (control->height() < 28 || !control->isVisible()) return false;
      click(control, control->rect().center()); return true;
    };
    const auto anchor_view = [&](std::size_t index) { return canvas_->view_point_for_world(positions[index]); };
    click(canvas_, anchor_view(0));
    // The first tag comes from Select > Create Point Selection Tag; the tag page and its
    // Create button only show once a tag is active.
    auto* create_first = findChild<QAction*>(QStringLiteral("CreatePointSelectionTagAction"));
    if (editor_.session.selected_path_components().size() != 1 || !create_first || !create_first->isEnabled())
      return fail("pointer anchor selection and create menu action");
    create_first->trigger(); QApplication::processEvents();
    if (!editor_.point_tags.selected_point_selection_tag() || !button("PointTagCreate") ||
        !button("PointTagCreate")->isVisible())
      return fail("first tag opens the Point Selection tag page");
    const auto first = *editor_.point_tags.selected_point_selection_tag();
    if (!active_tag().contains(ids[0])) return fail("create selected anchor");
    click(canvas_, anchor_view(1));
    if (active_tag().contains(ids[1])) return fail("ordinary selection changes tag");
    if (!press_button("PointTagCreate") || !editor_.point_tags.selected_point_selection_tag())
      return fail("multiple tags");
    const auto second = *editor_.point_tags.selected_point_selection_tag();
    auto* name = attributes_panel_->point_tag_controls()->findChild<QLineEdit*>(QStringLiteral("PointTagName"));
    if (!name) return fail("tag name field");
    name->setFocus(); key(name, Qt::Key_A, Qt::ControlModifier);
    key(name, Qt::Key_R, {}, QStringLiteral("Right side")); key(name, Qt::Key_Return);
    if (active_tag().name != "Right side") return fail("keyboard rename");
    name->setFocus(); key(name, Qt::Key_A, Qt::ControlModifier);
    key(name, Qt::Key_X, {}, QStringLiteral("Cancelled")); key(name, Qt::Key_Escape);
    if (name->text() != QStringLiteral("Right side")) return fail("name Escape cancellation");
    const auto row_for = [&](const Uuid& id) -> QModelIndex {
      return object_manager_->tree()->rowIndex(QString::fromStdString(id.text()));
    };
    auto row = row_for(first.tag);
    if (!row.isValid()) return fail("owner tag row");
    object_manager_->tree()->scrollTo(row);
    click(object_manager_->tree()->viewport(), object_manager_->tree()->visualRect(row).center());
    if (!editor_.point_tags.active_point_selection_tag() || active_tag().id != first.tag ||
        attributes_panel_->tabs()->tabText(0) != QStringLiteral("Selection Tag")) return fail("tag click opens Attributes");
    if (active_tag().name != "Point Selection")
      return fail("switching tags must not commit stale name to another tag");
    const auto temporary = editor_.session.selected_path_components();
    if (!press_button("PointTagEdit") || !editor_.point_tags.point_tag_editing() ||
        editor_.session.selected_path_components() != temporary) return fail("explicit mode preserves temporary selection");
    click(canvas_, anchor_view(2), Qt::ShiftModifier);
    if (!editor_.point_tags.active_point_selection_tag() || active_tag().members.size() != 2) {
      std::fprintf(stderr, "shift: editing=%d members=%zu target=%g,%g node=%d status=%s\n",
          editor_.point_tags.point_tag_editing(), editor_.point_tags.active_point_selection_tag() ? active_tag().members.size() : 999,
          anchor_view(2).x(), anchor_view(2).y(), canvas_->node_tool_active(), status_bar_->message().toUtf8().constData());
      return fail("Shift adds");
    }
    click(canvas_, anchor_view(0), Qt::ControlModifier);
    if (active_tag().contains(ids[0])) return fail("Ctrl subtracts");
    const auto before_gesture = editor_.session.undo_size();
    const auto before_revision = editor_.session.document().mutation_revision();
    const auto top_left = canvas_->view_point_for_world({140, 160});
    const auto bottom_right = canvas_->view_point_for_world({450, 450});
    mouse(canvas_, QEvent::MouseButtonPress, top_left);
    mouse(canvas_, QEvent::MouseMove, bottom_right);
    if (editor_.session.document().mutation_revision() != before_revision) return fail("marquee move mutates document");
    key(canvas_, Qt::Key_Escape);
    if (editor_.session.undo_size() != before_gesture || !editor_.point_tags.point_tag_editing()) return fail("cancel marquee only");
    mouse(canvas_, QEvent::MouseButtonPress, top_left);
    mouse(canvas_, QEvent::MouseMove, bottom_right);
    mouse(canvas_, QEvent::MouseButtonRelease, bottom_right);
    if (active_tag().members.size() != 4 || editor_.session.undo_size() != before_gesture + 1)
      return fail("one released marquee transaction");
    if (editor_.session.selected_path_components() != temporary) return fail("marquee changes temporary selection");
    if (!editor_.session.undo().ok || active_tag().members.size() != 1 || !editor_.session.redo().ok)
      return fail("marquee undo redo");
    sync_panels(); canvas_->submit_scene();
    settle_compositor_for_capture();
    externally_composed_native_widget(*this).save(output + QStringLiteral("/editing-1920.png"));
    const auto canvas_image = externally_composed_canvas(*canvas_);
    if (canvas_image.isNull()) return fail("native desktop capture unavailable");
    std::size_t cyan{};
    for (int y = 0; y < canvas_image.height(); ++y) for (int x = 0; x < canvas_image.width(); ++x) {
      const auto color = canvas_image.pixelColor(x, y);
      if (color.red() < 140 && color.green() > 180 && color.blue() > 190) ++cyan;
    }
    if (cyan < 30) return fail("composed Skia cyan member fills");
    key(canvas_, Qt::Key_Escape);
    if (editor_.point_tags.point_tag_editing()) return fail("Escape exits tag mode");
    click(canvas_, anchor_view(0));
    if (active_tag().members.size() != 4) return fail("normal selection after leaving");
    if (!press_button("PointTagStore") || active_tag().members.size() != 1)
      return fail("explicit store");
    if (!press_button("PointTagInvert") || active_tag().members.size() != 3 ||
        !press_button("PointTagRestore") || editor_.session.selected_path_components().size() != 3)
      return fail("invert and restore");
    if (!press_button("PointTagClear") || !active_tag().members.empty())
      return fail("clear");
    sync_panels(); canvas_->submit_scene(); settle_compositor_for_capture();
    externally_composed_native_widget(*this).save(output + QStringLiteral("/empty-1920.png"));
    resize(1280, 820); apply_layout(); canvas_->submit_scene();
    // Invert is the bottom-most tag action; tags are deleted with the ordinary Delete command.
    auto* bottom_action = button("PointTagInvert");
    if (!bottom_action) return fail("bottom tag action");
    attributes_panel_->point_tag_scroll()->ensureWidgetVisible(bottom_action);
    QApplication::processEvents();
    if (!attributes_panel_->point_tag_scroll()->viewport()->rect().contains(bottom_action->mapTo(
            attributes_panel_->point_tag_scroll()->viewport(), bottom_action->rect().center())))
      return fail("narrow inspector bottom actions are unreachable");
    settle_compositor_for_capture();
    externally_composed_native_widget(*this).save(output + QStringLiteral("/narrow-actions.png"));
    attributes_panel_->point_tag_scroll()->ensureWidgetVisible(name);
    settle_compositor_for_capture();
    externally_composed_native_widget(*this).save(output + QStringLiteral("/narrow.png"));
    resize(1920, 1080); apply_layout(); sync_panels();
    delete_selected_objects();
    if (editor_.point_tags.active_point_selection_tag()) return fail("delete tag");
    if (!editor_.session.undo().ok || !editor_.point_tags.active_point_selection_tag()) return fail("undo deleted tag");
    const auto saved = std::filesystem::path(output.toStdWString()) / "authored-tags.vecto";
    if (!editor_.session.save(saved).ok || !editor_.session.open(saved).ok || editor_.point_tags.active_point_selection_tag() ||
        editor_.session.document().find_path(owner)->point_selection_tags.size() != 2) return fail("save reopen tags");
    (void)editor_.point_tags.select_point_selection_tag(second);
    if (!editor_.point_tags.active_point_selection_tag() || active_tag().name != "Right side")
      return fail("second tag remains independent");
    if (!run_point_selection_tag_stress(output)) return fail("viewport performance gate");
    std::fprintf(stdout, "Point Selection Tag UI passed: pointer/keyboard, two tags, rename/cancel, mode, click add/subtract, marquee/cancel/history, cyan fills, actions, save/load\n");
    QApplication::exit(0);
  }
