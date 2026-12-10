// Text smokes of the Windows desktop harness: artistic text interaction and the
// slice 002 rich text, portable font style and area text canvas checks.
#include "desktop_harness_window.hpp"

#ifdef _WIN32

#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QStringList>
#include <QtWidgets/QToolButton>

namespace vecto_desktop {

void DesktopHarnessWindow::run_artistic_text_interaction_smoke() {
  bool activated{}, created{}, typed{}, settings{}, primitive{},
      initial_range_placed{}, handle_hovered{}, empty_handle_dragged{},
      range_auto_extended{}, handle_started{}, handles{}, reselected{},
      mistaken_creation_undoable{},
      empty_reselected{}, context_menu_survived{}, object_manager_delete{};
  const auto circle_result = editor_.creation.create_circle();
  const auto circle = editor_.session.selection().primary;
  canvas_->submit_scene();
  QApplication::processEvents();
  if (circle_result.ok && circle) {
    const auto source = std::ranges::find_if(
        editor_.frame.scene().items,
        [&](const vecto::core::DrawItem& item) {
          return item.owner == *circle && item.path;
        });
    if (source != editor_.frame.scene().items.end() && source->path) {
      const auto table = vecto::geometry::build_arc_length_table(
          *source->path, vecto::core::EvaluationQuality::interactive);
      if (!table.contours.empty()) {
        const auto local = vecto::geometry::path_coordinate_at(table, 0, 0.2).point;
        const auto world = vecto::core::transform_point(source->world_matrix, local);
        const QPointF view = canvas_->view_point_for_world(world);
        const auto drag_local = vecto::geometry::path_coordinate_at(
            table, 0, 0.55).point;
        const auto drag_world = vecto::core::transform_point(
            source->world_matrix, drag_local);
        const QPointF creation_end = canvas_->view_point_for_world(drag_world);
        const auto empty_drag_local = vecto::geometry::path_coordinate_at(
            table, 0, 0.65).point;
        const auto empty_drag_world = vecto::core::transform_point(
            source->world_matrix, empty_drag_local);
        const QPointF empty_drag_end =
            canvas_->view_point_for_world(empty_drag_world);
        canvas_->activate_artistic_text_tool();
        activated = canvas_->artistic_text_tool_active();
        QMouseEvent press(QEvent::MouseButtonPress, view,
                          canvas_->mapToGlobal(view.toPoint()), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &press);
        QMouseEvent creation_drag(
            QEvent::MouseMove, creation_end,
            canvas_->mapToGlobal(creation_end.toPoint()), Qt::NoButton,
            Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &creation_drag);
        QMouseEvent release(QEvent::MouseButtonRelease, creation_end,
                            canvas_->mapToGlobal(creation_end.toPoint()),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &release);
        QApplication::processEvents();
        created = editor_.session.text_edit().has_value();
        const auto text = editor_.session.selection().primary;
        primitive = text && editor_.session.document().find_text(*text) &&
            editor_.session.document().find_text(*text)->path_binding &&
            editor_.session.document().find_text(*text)->path_binding->path == *circle;
        const auto initial_start =
            canvas_->artistic_text_handle_geometry(true);
        const auto initial_end =
            canvas_->artistic_text_handle_geometry(false);
        const bool initially_separated = initial_start && initial_end &&
            QLineF(initial_start->center(), initial_end->center()).length() > 44.0;
        if (text) {
          const auto* intent = editor_.session.document().find_text(*text);
          initial_range_placed = intent && intent->path_binding &&
              std::abs(intent->path_binding->start - 0.2) < 0.03 &&
              std::abs(intent->path_binding->end - 0.55) < 0.03 &&
              !intent->path_binding->flip_direction;
        }
        if (created) {
          if (const auto target =
                  canvas_->artistic_text_handle_geometry(false)) {
            const QPointF handle_view = target->center();
            QMouseEvent handle_hover(
                QEvent::MouseMove, handle_view,
                canvas_->mapToGlobal(handle_view.toPoint()), Qt::NoButton,
                Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas_, &handle_hover);
            handle_hovered =
                canvas_->artistic_text_handle_highlighted(false);
            QMouseEvent empty_handle_press(
                QEvent::MouseButtonPress, handle_view,
                canvas_->mapToGlobal(handle_view.toPoint()), Qt::LeftButton,
                Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(canvas_, &empty_handle_press);
            const bool started_empty_drag =
                canvas_->artistic_text_handle_drag_active();
            QMouseEvent empty_handle_move(
                QEvent::MouseMove, empty_drag_end,
                canvas_->mapToGlobal(empty_drag_end.toPoint()), Qt::NoButton,
                Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(canvas_, &empty_handle_move);
            QMouseEvent empty_handle_release(
                QEvent::MouseButtonRelease, empty_drag_end,
                canvas_->mapToGlobal(empty_drag_end.toPoint()), Qt::LeftButton,
                Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas_, &empty_handle_release);
            QApplication::processEvents();
            const auto* moved_empty = text
                ? editor_.session.document().find_text(*text) : nullptr;
            empty_handle_dragged = started_empty_drag &&
                editor_.session.text_edit() && moved_empty &&
                moved_empty->path_binding &&
                std::abs(moved_empty->path_binding->end - 0.65) < 0.03;
          }
          if (text) {
            const auto shortened = editor_.creation.update_artistic_text_range(
                *text, 0.2, 0.3, false);
            if (shortened.ok) canvas_->submit_scene();
          }
          auto& widget = canvas_->text_editor_widget();
          QKeyEvent key_press(QEvent::KeyPress, Qt::Key_A,
                              Qt::NoModifier, QStringLiteral("Artistic text"));
          QApplication::sendEvent(&widget, &key_press);
          QKeyEvent key_release(QEvent::KeyRelease, Qt::Key_A,
                                Qt::NoModifier, QStringLiteral("Artistic text"));
          QApplication::sendEvent(&widget, &key_release);
          QApplication::processEvents();
          const auto* intent = text
              ? editor_.session.document().find_text(*text) : nullptr;
          typed = intent && intent->content == "Artistic text" &&
              widget.hasFocus();
          if (intent && intent->path_binding) {
            double available = intent->path_binding->end -
                               intent->path_binding->start;
            if (available <= 0.0) available += 1.0;
            range_auto_extended = available > 0.1 + 1.0e-6;
          }
          if (text) {
            const auto before = editor_.session.document().find_text(*text)
                ->path_binding->start;
            const auto target = canvas_->artistic_text_handle_geometry(true);
            if (target) {
              const QPointF canvas_press =
                  target->center() + QPointF(18.0, 0.0);
              const QPoint global_press =
                  canvas_->mapToGlobal(canvas_press.toPoint());
              QWidget* input_surface = widget.viewport();
              const QPointF editor_press =
                  input_surface->mapFromGlobal(global_press);
              const QPoint global_hover = canvas_->mapToGlobal(
                  target->center().toPoint());
              const QPointF editor_hover =
                  input_surface->mapFromGlobal(global_hover);
              QMouseEvent editor_handle_hover(
                  QEvent::MouseMove, editor_hover, global_hover,
                  Qt::NoButton, Qt::NoButton, Qt::NoModifier);
              QApplication::sendEvent(input_surface, &editor_handle_hover);
              handle_hovered = handle_hovered &&
                  input_surface->cursor() == system_cursor(Qt::PointingHandCursor);
              QMouseEvent start_press(
                  QEvent::MouseButtonPress, editor_press, global_press,
                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
              QApplication::sendEvent(input_surface, &start_press);
              handle_started = canvas_->artistic_text_handle_drag_active();
              const QPoint global_dragged = global_press + QPoint(90, 45);
              const QPointF editor_dragged =
                  input_surface->mapFromGlobal(global_dragged);
              QMouseEvent drag_move(
                  QEvent::MouseMove, editor_dragged, global_dragged,
                  Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
              QApplication::sendEvent(input_surface, &drag_move);
              QMouseEvent drag_release(
                  QEvent::MouseButtonRelease, editor_dragged, global_dragged,
                  Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
              QApplication::sendEvent(input_surface, &drag_release);
              QApplication::processEvents();
              const auto* moved = editor_.session.document().find_text(*text);
              handles = initially_separated && moved && moved->path_binding &&
                  moved->path_binding->start != before &&
                  editor_.session.text_edit().has_value();
            }
          }
          QKeyEvent accept(QEvent::KeyPress, Qt::Key_Return,
                           Qt::ControlModifier);
          QApplication::sendEvent(&widget, &accept);
          QApplication::processEvents();
          if (text) {
            const std::size_t text_count = editor_.session.document().texts().size();
            const auto text_item = std::ranges::find(
                editor_.frame.scene().items, *text,
                &vecto::core::DrawItem::source);
            if (text_item != editor_.frame.scene().items.end() &&
                text_item->text_layout &&
                !text_item->text_layout->glyphs.empty()) {
              const auto& glyph = text_item->text_layout->glyphs[
                  text_item->text_layout->glyphs.size() / 2];
              const auto move = std::ranges::find(
                  glyph.outline->elements, vecto::core::PathVerb::move,
                  &vecto::core::PathElement::verb);
              const auto local = move != glyph.outline->elements.end()
                  ? move->points[0] : glyph.position;
              const QPointF glyph_view = canvas_->view_point_for_world(
                  vecto::core::transform_point(text_item->world_matrix, local));
              QMouseEvent select_press(
                  QEvent::MouseButtonPress, glyph_view,
                  canvas_->mapToGlobal(glyph_view.toPoint()), Qt::LeftButton,
                  Qt::LeftButton, Qt::NoModifier);
              QApplication::sendEvent(canvas_, &select_press);
              QMouseEvent select_release(
                  QEvent::MouseButtonRelease, glyph_view,
                  canvas_->mapToGlobal(glyph_view.toPoint()), Qt::LeftButton,
                  Qt::NoButton, Qt::NoModifier);
              QApplication::sendEvent(canvas_, &select_release);
              QApplication::processEvents();
              reselected = editor_.session.text_edit() &&
                  editor_.session.text_edit()->owner == *text &&
                  editor_.session.document().texts().size() == text_count;
              if (reselected) {
                QKeyEvent finish_reselection(
                    QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
                QApplication::sendEvent(&widget, &finish_reselection);
                QApplication::processEvents();
                const auto empty_local = vecto::geometry::path_coordinate_at(
                    table, 0, 0.85).point;
                const auto circle_world =
                    editor_.session.document().world_matrix(*circle);
                const QPointF empty_view = canvas_->view_point_for_world(
                    circle_world
                        ? vecto::core::transform_point(*circle_world, empty_local)
                        : empty_local);
                QMouseEvent mistaken_press(
                    QEvent::MouseButtonPress, empty_view,
                    canvas_->mapToGlobal(empty_view.toPoint()), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(canvas_, &mistaken_press);
                QMouseEvent mistaken_release(
                    QEvent::MouseButtonRelease, empty_view,
                    canvas_->mapToGlobal(empty_view.toPoint()), Qt::LeftButton,
                    Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(canvas_, &mistaken_release);
                QApplication::processEvents();
                if (editor_.session.text_edit() &&
                    editor_.session.document().texts().size() == text_count + 1) {
                  QKeyEvent undo_mistake(
                      QEvent::KeyPress, Qt::Key_Z, Qt::ControlModifier);
                  QApplication::sendEvent(&widget, &undo_mistake);
                  QApplication::processEvents();
                  mistaken_creation_undoable = !editor_.session.text_edit() &&
                      editor_.session.document().texts().size() == text_count;
                }
                if (mistaken_creation_undoable) {
                  const auto authored_empty_local =
                      vecto::geometry::path_coordinate_at(table, 0, 0.92).point;
                  const auto current_circle_world =
                      editor_.session.document().world_matrix(*circle);
                  const QPointF authored_empty_view =
                      canvas_->view_point_for_world(current_circle_world
                          ? vecto::core::transform_point(
                                *current_circle_world, authored_empty_local)
                          : authored_empty_local);
                  QMouseEvent empty_press(
                      QEvent::MouseButtonPress, authored_empty_view,
                      canvas_->mapToGlobal(authored_empty_view.toPoint()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                  QApplication::sendEvent(canvas_, &empty_press);
                  QMouseEvent empty_release(
                      QEvent::MouseButtonRelease, authored_empty_view,
                      canvas_->mapToGlobal(authored_empty_view.toPoint()),
                      Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                  QApplication::sendEvent(canvas_, &empty_release);
                  QApplication::processEvents();
                  const auto empty_id = editor_.session.text_edit()
                      ? std::optional{editor_.session.text_edit()->owner} : std::nullopt;
                  if (empty_id && *empty_id != *text) {
                    QKeyEvent finish_empty(
                        QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
                    QApplication::sendEvent(&widget, &finish_empty);
                    QApplication::processEvents();
                    (void)editor_.session.set_selection(*circle);
                    canvas_->submit_scene();
                    QMouseEvent reselect_empty_press(
                        QEvent::MouseButtonPress, authored_empty_view,
                        canvas_->mapToGlobal(authored_empty_view.toPoint()),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QApplication::sendEvent(canvas_, &reselect_empty_press);
                    QMouseEvent reselect_empty_release(
                        QEvent::MouseButtonRelease, authored_empty_view,
                        canvas_->mapToGlobal(authored_empty_view.toPoint()),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(canvas_, &reselect_empty_release);
                    QApplication::processEvents();
                    empty_reselected = editor_.session.text_edit() &&
                        editor_.session.text_edit()->owner == *empty_id;
                    if (empty_reselected) {
                      const auto empty_row =
                          object_manager_->tree()->rowIndex(QString::fromStdString(empty_id->text()));
                      if (empty_row.isValid()) {
                        const QPoint menu_point =
                            object_manager_->tree()->visualRect(empty_row).center();
                        QTimer::singleShot(0, [] {
                          for (auto* top_level : QApplication::topLevelWidgets())
                            if (auto* menu = qobject_cast<QMenu*>(top_level))
                              menu->close();
                        });
                        object_manager_->tree()->customContextMenuRequested(menu_point);
                        QApplication::processEvents();
                        context_menu_survived = !editor_.session.text_edit() &&
                            editor_.session.document().find_text(*empty_id);
                      }
                      delete_selected_objects();
                      object_manager_delete = context_menu_survived &&
                          !editor_.session.text_edit() &&
                          !editor_.session.document().find_text(*empty_id);
                    }
                  }
                }
              }
            }
          }
        }
        sync_panels();
        // ArtisticTextBar shows while the Artistic Text tool is active or an
        // artistic text is selected. Its checkboxes are MixedStateCheckBox,
        // which is always tristate; a single selection must not be mixed.
        const bool bar_visible = artistic_text_context_->isVisible();
        const bool fields_visible = artistic_text_context_->flip()->isVisible() &&
            artistic_text_context_->offset()->isVisible() &&
            artistic_text_context_->deform()->isVisible();
        const auto flip_state = artistic_text_context_->flip()->checkState();
        const auto deform_state = artistic_text_context_->deform()->checkState();
        settings = bar_visible && fields_visible &&
            flip_state != Qt::PartiallyChecked &&
            deform_state != Qt::PartiallyChecked;
        if (!settings)
          std::fprintf(stderr,
              "Artistic Text settings bar: visible=%d fields=%d flip=%d deform=%d "
              "tool=%d selected=%zu text-edit=%d\n",
              bar_visible, fields_visible, static_cast<int>(flip_state),
              static_cast<int>(deform_state),
              canvas_->artistic_text_tool_active(),
              editor_.session.selection().ordered.size(),
              editor_.session.text_edit().has_value());
      }
    }
  }
  if (!(activated && created && typed && settings && primitive &&
        initial_range_placed && handle_hovered && empty_handle_dragged &&
        range_auto_extended && handles && reselected &&
        mistaken_creation_undoable && empty_reselected &&
        context_menu_survived && object_manager_delete))
    std::fprintf(stderr,
        "Artistic Text interaction smoke failed: active=%d create=%d type=%d settings=%d primitive=%d initial-range=%d hover=%d empty-handle=%d auto-extend=%d handle-start=%d handles=%d reselect=%d undo-mistake=%d empty-reselect=%d context-menu=%d manager-delete=%d\n",
        activated, created, typed, settings, primitive, initial_range_placed,
        handle_hovered, empty_handle_dragged, range_auto_extended,
        handle_started, handles, reselected,
        mistaken_creation_undoable, empty_reselected, context_menu_survived,
        object_manager_delete);
  qApp->exit(activated && created && typed && settings && primitive &&
                     initial_range_placed && handle_hovered &&
                     empty_handle_dragged && range_auto_extended && handles &&
                     reselected && mistaken_creation_undoable &&
                     empty_reselected && context_menu_survived &&
                     object_manager_delete
                 ? 0 : 1);
}

bool DesktopHarnessWindow::exercise_slice002_rich_text_widget_edit() {
  if (!slice002_smoke_ || editor_.session.document().texts().size() != 1) return !slice002_smoke_;
  const auto id = editor_.session.document().texts().front().id;
  bool word_selection_ok{};
  bool text_selection_follows_window_move{};
  bool controls_ok{};
  bool range_format_ok{};
  bool font_popup_ok{};
  bool font_hover_ok{};
  bool font_single_click_ok{};
  bool passed = editor_.text.begin_text_edit(id).ok;
  passed &= editor_.text.set_text_selection(0, editor_.session.document().find_text(id)->content.size()).ok;
  passed &= editor_.text.set_typing_attributes({}).ok;
  passed &= editor_.text.replace_text_selection(
      "office center \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7").ok;
  vecto::core::TextStyleOverride red;
  red.color = vecto::core::Color{230, 45, 35, 255};
  passed &= editor_.text.set_text_selection(0, 6).ok;
  passed &= editor_.text.set_typing_attributes(red).ok;
  passed &= editor_.text.replace_text_selection("office").ok;
  vecto::core::TextStyleOverride blue;
  blue.color = vecto::core::Color{35, 95, 230, 255};
  passed &= editor_.text.set_text_selection(14, 24).ok;
  passed &= editor_.text.set_typing_attributes(blue).ok;
  passed &= editor_.text.replace_text_selection("\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7").ok;
  passed &= editor_.text.commit_text_edit().ok;
  const auto seeded = *editor_.session.document().find_text(id);
  passed &= seeded.spans.size() == 2 && seeded.spans[0].start == 0 &&
      seeded.spans[0].end == 6 && seeded.spans[0].style.color == red.color &&
      seeded.spans[1].start == 14 && seeded.spans[1].end == 24 &&
      seeded.spans[1].style.color == blue.color;
  const bool setup_ok = passed;

  const auto history = editor_.session.undo_size();
  const bool typed_edit_began = editor_.text.begin_text_edit(id).ok;
  passed &= typed_edit_began;
  canvas_->update_overlays();
  auto* widget = &canvas_->text_editor_widget();
  const bool typed_widget_visible = widget != nullptr && widget->isVisible();
  passed &= typed_widget_visible;
  long long omega_anchor{-1};
  long long omega_caret{-1};
  long long bang_anchor{-1};
  long long bang_caret{-1};
  if (widget) {
    const auto target_glyph = std::ranges::find_if(widget->evaluated_glyphs(), [](const auto& glyph) {
      return glyph.utf16_start >= 7 && glyph.utf16_start < 13;
    });
    if (target_glyph != widget->evaluated_glyphs().end()) {
      const QPointF word_point = target_glyph->area.center();
      QMouseEvent word_double_click(
          QEvent::MouseButtonDblClick, word_point,
          widget->viewport()->mapToGlobal(word_point.toPoint()), Qt::LeftButton,
          Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(widget->viewport(), &word_double_click);
      word_selection_ok = widget->textCursor().selectedText() == QStringLiteral("center");
      passed &= word_selection_ok;
    } else {
      passed = false;
    }
    if (word_selection_ok) {
      const QPoint window_position = pos();
      const QPoint canvas_before = canvas_->mapToGlobal(QPoint{});
      const QPoint selection_before = widget->geometry().topLeft();
      move(window_position + QPoint(23, 17));
      QApplication::processEvents();
      const QPoint canvas_delta = canvas_->mapToGlobal(QPoint{}) - canvas_before;
      const QPoint selection_delta = widget->geometry().topLeft() - selection_before;
      text_selection_follows_window_move = !canvas_delta.isNull() &&
          selection_delta == canvas_delta;
      move(window_position);
      QApplication::processEvents();
    }
    passed &= text_selection_follows_window_move;
    auto cursor = widget->textCursor();
    cursor.setPosition(8);
    cursor.setPosition(9, QTextCursor::KeepAnchor);
    widget->setTextCursor(cursor);
    // Omega (U+03A9); the document stores it as two UTF-8 bytes, so the caret lands at 10.
    cursor.insertText(QString(QChar(0x03A9)));
    QApplication::processEvents();
    const auto* state = editor_.session.text_edit() ? &*editor_.session.text_edit() : nullptr;
    omega_anchor = state ? static_cast<long long>(state->anchor) : -1;
    omega_caret = state ? static_cast<long long>(state->caret) : -1;
    passed &= state && state->anchor == 10 && state->caret == 10;

    cursor = widget->textCursor();
    cursor.setPosition(6);
    widget->setTextCursor(cursor);
    cursor.insertText(QStringLiteral("!"));
    QApplication::processEvents();
    state = editor_.session.text_edit() ? &*editor_.session.text_edit() : nullptr;
    bang_anchor = state ? static_cast<long long>(state->anchor) : -1;
    bang_caret = state ? static_cast<long long>(state->caret) : -1;
    passed &= state && state->anchor == 7 && state->caret == 7;
  }
  const bool typed_commit = editor_.text.commit_text_edit().ok;
  const auto typed_undo = editor_.session.undo_size();
  passed &= typed_commit && typed_undo == history + 1;
  const auto edited = *editor_.session.document().find_text(id);
  // UTF-8 bytes of Omega are spelled out for the same code-page reason.
  const bool typed_content =
      edited.content == "office! c\xCE\xA9nter \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7";
  passed &= typed_content;
  // A collapsed caret types with the style of the character before it
  // (text_insertion_style), so the '!' typed after "office" extends the red span.
  const bool typed_spans = edited.spans.size() == 2 && edited.spans[0].start == 0 &&
      edited.spans[0].end == 7 && edited.spans[0].style.color == red.color &&
      edited.spans[1].start == 16 && edited.spans[1].end == 26 &&
      edited.spans[1].style.color == blue.color;
  passed &= typed_spans;
  const bool typed_ok = passed;
  if (setup_ok && !typed_ok) {
    std::fprintf(stderr,
        "Slice 002 typed detail: edit_began=%d widget_visible=%d omega=%lld/%lld expected=10/10 "
        "bang=%lld/%lld expected=7/7 commit=%d undo=%zu expected=%zu content_ok=%d "
        "content='%s' spans_ok=%d span_count=%zu\n",
        typed_edit_began, typed_widget_visible, omega_anchor, omega_caret, bang_anchor,
        bang_caret, typed_commit, static_cast<std::size_t>(typed_undo),
        static_cast<std::size_t>(history + 1), typed_content, edited.content.c_str(),
        typed_spans, edited.spans.size());
    for (const auto& span : edited.spans) {
      std::fprintf(stderr,
                   "Slice 002 typed span: %zu-%zu red=%d blue=%d (expected 0-7 red, 16-26 blue)\n",
                   static_cast<std::size_t>(span.start), static_cast<std::size_t>(span.end),
                   span.style.color == red.color, span.style.color == blue.color);
    }
  }

  passed &= editor_.text.begin_text_edit(id).ok;
  passed &= editor_.text.set_text_selection(0, 6).ok;
  canvas_->update_overlays();
  QDoubleSpinBox* selected_size{};
  for (auto* candidate : findChildren<QDoubleSpinBox*>(
           QString::fromLatin1(vecto::core::kTextSize.data(),
                               static_cast<qsizetype>(vecto::core::kTextSize.size())))) {
    if (candidate->isVisible()) { selected_size = candidate; break; }
  }
  QComboBox* selected_style{};
  for (auto* candidate : findChildren<QComboBox*>(QStringLiteral("fontStyle"))) {
    if (candidate->isVisible()) { selected_style = candidate; break; }
  }
  controls_ok = selected_size && selected_style;
  passed &= controls_ok;
  if (selected_size && selected_style) {
    selected_size->setFocus(Qt::OtherFocusReason);
    selected_size->setValue(72.0);
    QApplication::processEvents();
    selected_size->clearFocus();
    QApplication::processEvents();
    const int italic = selected_style->findText(QStringLiteral("Italic"));
    selected_style->setCurrentIndex(italic);
    QMetaObject::invokeMethod(selected_style, "activated", Qt::DirectConnection,
                              Q_ARG(int, italic));
  }
  const auto* formatted = editor_.session.document().find_text(id);
  range_format_ok = formatted && !formatted->spans.empty() &&
      formatted->spans.front().start == 0 && formatted->spans.front().end == 6 &&
      formatted->spans.front().style.size == 72.0 &&
      formatted->spans.front().style.font &&
      formatted->spans.front().style.font->style == "Italic";
  passed &= range_format_ok;
  // The family picker is the FontFamilyPopup (a Qt::Popup frame) opened by the
  // "fontFamily" button of the typography controls. It lists families only;
  // the face style stays with the "fontStyle" combo. Rows carry the family in
  // Qt::UserRole and the favorite flag in Qt::UserRole + 1.
  // Hover and click handlers read TabletInput::cursor_position(), i.e. the real
  // pointer, to tell the favorite star from the row, so this smoke drives the
  // picker's keyboard path (arrow-key preview, Return to choose) instead.
  const bool transaction_before_picker = editor_.session.transaction_active();
  QToolButton* family_button{};
  for (auto* candidate : findChildren<QToolButton*>(QStringLiteral("fontFamily"))) {
    if (candidate->isVisible() && candidate->isEnabled()) {
      family_button = candidate;
      break;
    }
  }
  // Guarded: preview and commit refresh the panels, which may rebuild them.
  QPointer<QWidget> font_popup;
  QPointer<QLineEdit> font_search;
  QPointer<QListWidget> font_list;
  int target_row = -1;
  QString target_family;
  if (family_button) {
    family_button->click();
    QApplication::processEvents();
    for (auto* candidate : findChildren<QWidget*>(QStringLiteral("FontFamilyPopup"))) {
      if (candidate->isVisible() && candidate->isWindow()) {
        font_popup = candidate;
        break;
      }
    }
  }
  if (font_popup) {
    font_search = font_popup->findChild<QLineEdit*>(
        QStringLiteral("fontSearch"), Qt::FindDirectChildrenOnly);
    font_list = font_popup->findChild<QListWidget*>(
        QStringLiteral("fontResults"), Qt::FindDirectChildrenOnly);
  }
  // Inspector rebuilds after the commit may delete these widgets; the failure
  // report below uses only these captured values.
  const bool family_button_found = family_button != nullptr;
  const bool picker_opened = !font_popup.isNull();
  const bool search_found = !font_search.isNull();
  const int font_rows = font_list ? static_cast<int>(font_list->count()) : -1;
  font_popup_ok = search_found && font_rows > 0;
  passed &= font_popup_ok;
  if (font_popup_ok) {
    const auto* before = editor_.session.document().find_text(id);
    std::string current_family;
    if (before) {
      current_family = before->font.family;
      if (!before->spans.empty() && before->spans.front().style.font &&
          before->spans.front().style.font->family)
        current_family = *before->spans.front().style.font->family;
    }
    // Prefer a TrueType family every Windows install ships. The first listed
    // family can be a legacy bitmap font (for example "8514oem") that
    // DirectWrite cannot load, which makes the round trip unreliable.
    const QStringList preferred{QStringLiteral("Arial"), QStringLiteral("Segoe UI"),
                                QStringLiteral("Tahoma"), QStringLiteral("Verdana")};
    for (const QString& wanted : preferred) {
      if (wanted.toStdString() == current_family) continue;
      for (int row = 0; row < font_list->count() && target_row < 0; ++row) {
        const QString family = font_list->item(row)->data(Qt::UserRole).toString();
        if (family.compare(wanted, Qt::CaseInsensitive) == 0) {
          target_row = row;
          target_family = family;
        }
      }
      if (target_row >= 0) break;
    }
    for (int row = 0; row < font_list->count() && target_row < 0; ++row) {
      const QString family = font_list->item(row)->data(Qt::UserRole).toString();
      if (!family.isEmpty() && family.toStdString() != current_family) {
        target_row = row;
        target_family = family;
      }
    }
  }
  if (target_row >= 0) {
    // Down from the previous row selects the target and queues its preview.
    const int count = font_list->count();
    font_list->setCurrentRow((target_row - 1 + count) % count);
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QApplication::sendEvent(font_search.data(), &down);
    const std::string target = target_family.toStdString();
    const auto previewed = [&] {
      const auto* text = editor_.session.document().find_text(id);
      return editor_.session.transaction_active() && text && !text->spans.empty() &&
          text->spans.front().style.font && text->spans.front().style.font->family &&
          *text->spans.front().style.font->family == target;
    };
    // The picker debounces previews (60 ms).
    QElapsedTimer preview_wait;
    preview_wait.start();
    while (!previewed() && preview_wait.elapsed() < 2000)
      QApplication::processEvents(QEventLoop::AllEvents, 20);
    font_hover_ok = font_popup && font_popup->isVisible() && font_list &&
        font_list->currentRow() == target_row && previewed();
    if (font_search) {
      QKeyEvent choose(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QApplication::sendEvent(font_search.data(), &choose);
      QApplication::processEvents();
    }
    const auto* chosen = editor_.session.document().find_text(id);
    font_single_click_ok = font_search && !(font_popup && font_popup->isVisible()) &&
        !editor_.session.transaction_active() && chosen && !chosen->spans.empty() &&
        chosen->spans.front().start == 0 && chosen->spans.front().end == 6 &&
        chosen->spans.front().style.font && chosen->spans.front().style.font->family &&
        *chosen->spans.front().style.font->family == target;
  }
  if (font_popup && font_popup->isVisible()) {
    font_popup->hide();
    QApplication::processEvents();
  }
  passed &= font_hover_ok && font_single_click_ok;
  const bool edit_committed = editor_.text.commit_text_edit().ok;
  passed &= edit_committed;

  const auto path = std::filesystem::temp_directory_path() /
      ("vecto-slice002-rich-text-" + std::to_string(GetCurrentProcessId()) + ".vecto");
  const bool saved = editor_.session.save(path).ok;
  passed &= saved;
  Editor reopened;
  const bool reopened_ok = reopened.session.open(path).ok;
  passed &= reopened_ok;
  const auto* reopened_text = reopened.session.document().find_text(id);
  const auto* final_edited = editor_.session.document().find_text(id);
  const bool content_round_trip = reopened_text && final_edited &&
      reopened_text->content == final_edited->content;
  const bool spans_round_trip = content_round_trip &&
      reopened_text->spans == final_edited->spans;
  passed &= spans_round_trip;
  std::error_code remove_error;
  std::filesystem::remove(path, remove_error);
  passed &= !remove_error;
  const bool undone = editor_.session.undo().ok;
  passed &= undone;
  canvas_->submit_scene();
  canvas_->update_overlays();
  // tx reports whether an edit transaction is still open at the end (expected 0).
  if (!passed) std::fprintf(stderr,
      "Slice 002 rich-text widget regression failed setup=%d typed=%d word=%d "
      "window_move=%d controls=%d "
      "format=%d tx_before_picker=%d family_button=%d picker=%d search=%d rows=%d "
      "popup=%d target_row=%d target='%s' preview=%d choose=%d edit_commit=%d "
      "save=%d reopen=%d content=%d spans=%d remove=%d undo=%d tx=%d\n",
      setup_ok, typed_ok, word_selection_ok, text_selection_follows_window_move, controls_ok,
      range_format_ok, transaction_before_picker, family_button_found,
      picker_opened, search_found, font_rows, font_popup_ok, target_row, qPrintable(target_family),
      font_hover_ok, font_single_click_ok, edit_committed,
      saved, reopened_ok, content_round_trip, spans_round_trip, !remove_error, undone,
      editor_.session.transaction_active());
  return passed;
}

bool DesktopHarnessWindow::exercise_slice002_portable_font_styles() {
  if (!slice002_smoke_ || editor_.session.document().texts().size() != 1) return !slice002_smoke_;
  const auto id = editor_.session.document().texts().front().id;
  bool passed = editor_.session.set_selection(id).ok;
  struct StyleCase { const char* name; int weight; int stretch; QFont::Style style; };
  const std::array cases{
      StyleCase{"Bold", 700, 100, QFont::StyleNormal},
      StyleCase{"Condensed", 400, 75, QFont::StyleNormal},
      StyleCase{"Oblique", 400, 100, QFont::StyleOblique},
      StyleCase{"Bold Italic", 700, 100, QFont::StyleItalic}};
  std::vector<std::uint64_t> fingerprints;
  for (const auto& expected : cases) {
    QFont font(QStringLiteral("Noto Sans"));
    font.setWeight(static_cast<QFont::Weight>(expected.weight));
    font.setStretch(expected.stretch);
    font.setStyle(expected.style);
    const auto face = Slice002Controls::portable_face_info(
        QStringLiteral("Noto Sans"), QString::fromLatin1(expected.name), font);
    passed &= face.weight == expected.weight && face.stretch == expected.stretch &&
        face.style == expected.name;
    passed &= editor_.properties.set_properties({
        {std::string(vecto::core::kTextFontFamily), face.family},
        {std::string(vecto::core::kTextFontStyle), face.style},
        {std::string(vecto::core::kTextFontWeight), static_cast<double>(face.weight)},
        {std::string(vecto::core::kTextFontStretch), static_cast<double>(face.stretch)}},
        "Portable Font Request").ok;
    const auto* intent = editor_.session.document().find_text(id);
    const auto item = std::ranges::find(editor_.frame.scene().items, id,
                                        &vecto::core::DrawItem::source);
    passed &= intent && intent->font.style == expected.name &&
        intent->font.weight == expected.weight && intent->font.stretch == expected.stretch;
    if (item == editor_.frame.scene().items.end() || !item->text_layout) {
      passed = false;
    } else {
      passed &= std::ranges::find(fingerprints, item->text_layout->fingerprint) ==
          fingerprints.end();
      fingerprints.push_back(item->text_layout->fingerprint);
    }
  }
  passed &= fingerprints.size() == cases.size();
  if (!passed) std::fprintf(stderr, "Slice 002 portable font style regression failed\n");
  return passed;
}

bool DesktopHarnessWindow::exercise_slice002_area_text_canvas_drag() {
  if (!slice002_smoke_) return true;
  // The drag creates a second text; finish_smoke expects only the original one,
  // so everything this exercise adds is undone back to this history depth.
  const auto history_before_area = editor_.session.undo_size();
  canvas_->activate_text_tool();
  const QPointF start(420.0, 270.0);
  const QPointF end(690.0, 470.0);
  const auto projection = vecto::core::make_canvas_projection(
      editor_.frame.scene().artboard_bounds, canvas_->width(), canvas_->height(),
      canvas_->devicePixelRatioF(), {});
  const auto start_world = projection.view_to_world({start.x(), start.y()});
  QMouseEvent press(QEvent::MouseButtonPress, start, canvas_->mapToGlobal(start.toPoint()),
                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(canvas_, &press);
  const bool preview_started = canvas_->cursor() == system_cursor(Qt::CrossCursor);
  bool passed = preview_started;
  QMouseEvent move(QEvent::MouseMove, end, canvas_->mapToGlobal(end.toPoint()),
                   Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(canvas_, &move);
  const bool preview_dragged = canvas_->cursor() == system_cursor(Qt::CrossCursor);
  passed &= preview_dragged;
  QMouseEvent release(QEvent::MouseButtonRelease, end, canvas_->mapToGlobal(end.toPoint()),
                      Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(canvas_, &release);
  QApplication::processEvents();
  const auto id = editor_.session.selection().primary;
  const auto* area = id ? editor_.session.document().find_text(*id) : nullptr;
  const bool intent_ok = area && area->layout_mode == vecto::core::TextLayoutMode::area &&
      area->frame_width > 0.0 && area->frame_height > 0.0 &&
      std::abs(area->transform.position.x - start_world.x) < 1e-6 &&
      std::abs(area->transform.position.y - start_world.y) < 1e-6;
  passed &= intent_ok;
  const auto before = id ? std::ranges::find(editor_.frame.scene().items, *id,
                                              &vecto::core::DrawItem::source)
                         : editor_.frame.scene().items.end();
  const auto stable = before != editor_.frame.scene().items.end()
      ? before->transformed_bounds : vecto::core::Rect{};
  const bool empty_bounds = before != editor_.frame.scene().items.end() && !stable.empty();
  passed &= empty_bounds;
  const bool typed = editor_.text.replace_text_selection(
      "professional area text wraps without moving its authoritative frame").ok;
  passed &= typed;
  const auto after = id ? std::ranges::find(editor_.frame.scene().items, *id,
                                             &vecto::core::DrawItem::source)
                        : editor_.frame.scene().items.end();
  const bool stable_after_typing = after != editor_.frame.scene().items.end() &&
      after->transformed_bounds == stable && after->text_layout &&
      after->text_layout->lines.size() > 1;
  const std::size_t wrapped_lines = after != editor_.frame.scene().items.end() &&
      after->text_layout ? after->text_layout->lines.size() : 0U;
  passed &= stable_after_typing;
  const bool committed = editor_.text.commit_text_edit().ok;
  passed &= committed;
  bool reselected{};
  if (id) reselected = editor_.session.clear_selection().ok && editor_.session.set_selection(*id).ok;
  else passed = false;
  passed &= reselected;
  canvas_->submit_scene(); canvas_->update_overlays();
  const bool overlay = canvas_->selection_overlay().overlay_visible();
  passed &= overlay;
  bool text_hover_caret{};
  bool text_tool_reentry{};
  bool move_double_click_text_tool{};
  if (id && !stable.empty()) {
    const auto center = projection.world_to_view(
        {stable.x + stable.width * 0.5, stable.y + stable.height * 0.5});
    const QPointF point(center.x, center.y);
    const auto count = editor_.session.document().texts().size();
    canvas_->activate_text_tool();
    QMouseEvent text_hover(QEvent::MouseMove, point,
        canvas_->mapToGlobal(point.toPoint()), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &text_hover);
    text_hover_caret = canvas_->cursor() == system_cursor(Qt::IBeamCursor);
    QMouseEvent text_press(QEvent::MouseButtonPress, point,
        canvas_->mapToGlobal(point.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent text_release(QEvent::MouseButtonRelease, point,
        canvas_->mapToGlobal(point.toPoint()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &text_press);
    QApplication::sendEvent(canvas_, &text_release);
    text_tool_reentry = editor_.session.document().texts().size() == count && editor_.session.text_edit() &&
        editor_.session.text_edit()->owner == *id && canvas_->text_tool_active();
    canvas_->activate_move_tool();
    QMouseEvent text_double_click(QEvent::MouseButtonDblClick, point,
        canvas_->mapToGlobal(point.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &text_double_click);
    move_double_click_text_tool = editor_.session.text_edit() && editor_.session.text_edit()->owner == *id &&
        canvas_->text_tool_active();
    canvas_->activate_move_tool();
  }
  passed &= text_hover_caret && text_tool_reentry && move_double_click_text_tool;
  const auto move_regression = id
      ? exercise_text_frame_move_regression(*canvas_, editor_, *id)
      : TextFrameMoveRegression{};
  const bool frame_moved_from_empty_interior = move_regression.moved;
  const bool frame_handles_followed = move_regression.handles_followed;
  const bool frame_move_undone = move_regression.undone;
  passed &= frame_moved_from_empty_interior && frame_handles_followed &&
      frame_move_undone;
  bool frame_resized_without_scaling{};
  if (id) {
    const auto* before_resize = editor_.session.document().find_text(*id);
    const double width_before = before_resize ? before_resize->frame_width : 0.0;
    const auto scale_before = before_resize ? before_resize->transform.scale : vecto::core::Point{};
    if (const auto east = canvas_->transform_handle_geometry(3)) {
      const QPointF local = east->center();
      QMouseEvent handle_press(QEvent::MouseButtonPress, local,
                               canvas_->mapToGlobal(local.toPoint()), Qt::LeftButton,
                               Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &handle_press);
      const QPointF moved = local + QPointF(32.0, 0.0);
      QMouseEvent handle_move(QEvent::MouseMove, moved,
                              canvas_->mapToGlobal(moved.toPoint()), Qt::NoButton,
                              Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &handle_move);
      QMouseEvent handle_release(QEvent::MouseButtonRelease, moved,
                                 canvas_->mapToGlobal(moved.toPoint()), Qt::LeftButton,
                                 Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &handle_release);
      const auto* resized = editor_.session.document().find_text(*id);
      frame_resized_without_scaling = resized && resized->frame_width != width_before &&
          resized->transform.scale == scale_before;
    }
  }
  passed &= frame_resized_without_scaling;
  if (editor_.session.text_edit()) editor_.text.commit_text_edit();
  const bool resize_undone = editor_.session.undo().ok;
  passed &= resize_undone;
  // Creation and typing are separate history entries; unwind all of them so
  // the area text does not survive into the final item/text counts.
  bool unwound = true;
  while (unwound && editor_.session.undo_size() > history_before_area) {
    unwound = editor_.session.undo().ok;
  }
  const bool undone = unwound && editor_.session.undo_size() == history_before_area &&
      (!id || editor_.session.document().find_text(*id) == nullptr);
  passed &= undone;
  canvas_->submit_scene(); canvas_->update_overlays();
  if (!passed) std::fprintf(stderr,
      "Slice 002 area-text canvas drag regression failed preview=%d drag=%d intent=%d "
      "empty=%d typed=%d stable=%d commit=%d reselect=%d overlay=%d caret=%d "
      "reentry=%d double_tool=%d move=%d move_handles=%d move_undo=%d resize=%d undo=%d lines=%zu\n",
      preview_started, preview_dragged, intent_ok, empty_bounds, typed, stable_after_typing,
      committed, reselected, overlay, text_hover_caret, text_tool_reentry, move_double_click_text_tool,
      frame_moved_from_empty_interior, frame_handles_followed, frame_move_undone,
      frame_resized_without_scaling,
      undone, wrapped_lines);
  return passed;
}

}  // namespace vecto_desktop

#endif  // _WIN32
