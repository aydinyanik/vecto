#include "product_canvas.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

std::optional<core::Uuid> ProductCanvas::editable_text_at(QPointF point) const {
  const auto projection = current_projection();
  const auto world = projection.view_to_world({point.x(), point.y()});
  for (const auto* item : editor_.frame.hit_order(world)) {
    // A linked placement owns its whole frame; text behind it is not editable through it.
    if (item->composition_input && shown_on_artboard(item->owner, world) &&
        editor_.frame.hits(*item, world, 0.0))
      return std::nullopt;
    if (!item->text_layout || (item->owner != item->source &&
        !core::perspective_ancestor(editor_.session.document(), item->source, core::PerspectiveRole::plane)) ||
        !editor_.session.document().find_text(item->source) || !item->path)
      continue;
    // Text its artboard clips away at this point cannot be clicked into.
    if (!shown_on_artboard(item->source, world)) continue;
    if (canvas_group_scope() && canvas_pick_owner(item->source) != item->source) continue;
    if (editor_.frame.hits(*item, world, 12.0 / projection.scale))
      return item->source;
    // The text's own frame and path reach (unwarped geometry) at the click with its Corner Pins undone.
    const auto unpinned = editor_.frame.unpin(*item, world);
    if (!unpinned) continue;
    const auto at = *unpinned;
    const auto* text = editor_.session.document().find_text(item->source);
    const double padding = 10.0 / projection.scale;
    const auto& bounds = item->transformed_bounds;
    if (text && text->path_binding && !bounds.empty() &&
        at.x >= bounds.x - padding &&
        at.x <= bounds.x + bounds.width + padding &&
        at.y >= bounds.y - padding &&
        at.y <= bounds.y + bounds.height + padding)
      return item->source;
    const auto inverse = core::inverse(item->world_matrix);
    if (inverse && core::point_on_stroke(
            *item->path, core::transform_point(*inverse, at), 1.0,
            core::StrokeCap::round, 12.0 / projection.scale))
      return item->source;
  }
  // Empty Artistic Text has no evaluated glyph outline or bounds. While its
  // tool is active, its authored curve interval is still a real selectable
  // object: clicking that portion of the source curve re-enters text editing.
  if (artistic_text_tool_active_) {
    if (const auto hit = artistic_text_path_at(point)) {
      const auto& texts = editor_.session.document().texts();
      for (auto text = texts.rbegin(); text != texts.rend(); ++text) {
        if (!text->content.empty() || !text->path_binding) continue;
        const auto& binding = *text->path_binding;
        const bool in_interval = binding.start <= binding.end
            ? hit->normalized >= binding.start - 1.0e-6 &&
                  hit->normalized <= binding.end + 1.0e-6
            : hit->normalized >= binding.start - 1.0e-6 ||
                  hit->normalized <= binding.end + 1.0e-6;
        if (binding.path == hit->path && binding.contour == hit->contour &&
            in_interval)
          return text->id;
      }
    }
  }
  return std::nullopt;
}

bool ProductCanvas::begin_text_edit_at(QPointF point) {
  const auto target = editable_text_at(point);
  return target && begin_text_edit_object(*target);
}

bool ProductCanvas::begin_text_edit_object(const core::Uuid& owner) {
  if (!editor_.session.document().find_text(owner)) return false;
  if (editor_.session.document().effective_lock(owner, core::LockScope::transform) ||
      editor_.session.document().effective_lock(owner, core::LockScope::selection)) {
    failed_(QStringLiteral("Text object is locked")); return true;
  }
  if (editor_.session.text_edit() && editor_.session.text_edit()->owner != owner) {
    const auto result = finish_text_edit_for_external_action();
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return true; }
  }
  if (editor_.session.transaction_active()) {
    const auto result = editor_.session.commit_transaction();
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return true; }
  }
  activate_text_tool();
  if (!editor_.session.text_edit()) {
    const auto result = editor_.text.begin_text_edit(owner);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return true; }
  }
  const auto* text = editor_.session.document().find_text(owner);
  artistic_text_tool_active_ = text && text->path_binding.has_value();
  text_tool_active_ = !artistic_text_tool_active_;
  sync_text_overlay(); text_editor_->activateWindow(); text_editor_->raise();
  text_editor_->setFocus(Qt::MouseFocusReason);
  submit_scene_and_overlays(); changed_();
  return true;
}

void ProductCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
  if (pixel_selection_pointer(event->position(), event->modifiers(), 3, event->button())) { event->accept(); return; }
  if (event->button() != Qt::LeftButton) {
    QWidget::mouseDoubleClickEvent(event);
    return;
  }
  if (dragging_) {
    gesture_updates_.discard(); dragging_ = false; move_copy_drag_ = false;
    releaseMouse();
    (void)editor_.session.cancel_transaction();
  }
  if (enter_canvas_group(event->position()) || begin_text_edit_at(event->position())) {
    event->accept();
    return;
  }
  // Selection-locked artwork (such as a background) counts as empty canvas.
  const auto reference = object_reference_at_global(event->globalPosition().toPoint());
  if ((!reference ||
       editor_.session.document().effective_lock(*reference, core::LockScope::selection)) &&
      canvas_pick_candidates(event->position()).empty()) {
    fit_canvas();
    event->accept();
    return;
  }
  QWidget::mouseDoubleClickEvent(event);
}

core::ActionResult ProductCanvas::apply_widget_text_change() {
  if (!editor_.session.text_edit()) return {false, "text edit is not active"};
  const auto* intent = editor_.session.document().find_text(editor_.session.text_edit()->owner);
  if (!intent) return {false, "text edit target is unavailable"};
  const std::string before = intent->content;
  const QString widget_text = text_editor_->toPlainText();
  const QByteArray encoded = widget_text.toUtf8();
  const std::string after(encoded.constData(), static_cast<std::size_t>(encoded.size()));

  std::size_t prefix{};
  while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix]) ++prefix;
  while (prefix > 0 && (!core::utf8_boundary(before, prefix) ||
         !core::utf8_boundary(after, prefix))) --prefix;
  std::size_t suffix{};
  while (suffix < before.size() - prefix && suffix < after.size() - prefix &&
         before[before.size() - suffix - 1] == after[after.size() - suffix - 1]) ++suffix;
  while (suffix > 0 && (!core::utf8_boundary(before, before.size() - suffix) ||
         !core::utf8_boundary(after, after.size() - suffix))) --suffix;

  auto result = editor_.text.set_text_selection(prefix, before.size() - suffix);
  if (!result.ok) return result;
  result = editor_.text.replace_text_selection(
      std::string_view(after).substr(prefix, after.size() - prefix - suffix));
  if (!result.ok) return result;
  const auto cursor = text_editor_->textCursor();
  const auto anchor = utf16_to_utf8_offset(widget_text, cursor.anchor());
  const auto caret = utf16_to_utf8_offset(widget_text, cursor.position());
  if (!anchor || !caret) return {false, "widget selection is not a Unicode boundary"};
  result = editor_.text.set_text_selection(*anchor, *caret);
  if (!result.ok) return result;
  return extend_artistic_text_end_to_fit();
}

bool ProductCanvas::eventFilter(QObject* watched, QEvent* event) {
  if (watched == text_overlay_host_) {
    if (event->type() == QEvent::Move && text_editor_->isVisible()) {
      // CanvasTextEditor is a layered top-level tool window. Its geometry is in
      // screen coordinates, so moving the application does not move it as a
      // normal child; remap it from canvas coordinates on every host move.
      sync_text_overlay();
    }
    return QWidget::eventFilter(watched, event);
  }
  if (watched == text_editor_) {
    if (event->type() == QEvent::InputMethod && editor_.session.text_edit()) {
      const auto* input = static_cast<QInputMethodEvent*>(event);
      if (!input->commitString().isEmpty()) {
        const auto authoritative = text_editor_->toPlainText();
        const auto cursor = text_editor_->textCursor();
        int start_utf16 = cursor.hasSelection() ? cursor.selectionStart() : cursor.position();
        int end_utf16 = cursor.hasSelection() ? cursor.selectionEnd() : cursor.position();
        if (input->replacementStart() != 0 || input->replacementLength() != 0) {
          start_utf16 = cursor.position() + input->replacementStart();
          end_utf16 = start_utf16 + input->replacementLength();
        }
        const auto start = utf16_to_utf8_offset(authoritative, start_utf16);
        const auto end = utf16_to_utf8_offset(authoritative, end_utf16);
        const auto committed = input->commitString().toUtf8();
        const auto result = start && end
            ? editor_.text.commit_ime_composition(
                  std::string_view(committed.constData(), committed.size()),
                  *start, *end)
            : core::ActionResult{false,
                                 "IME commit range is not a Unicode boundary"};
        if (!result.ok) {
          failed_(QString::fromStdString(result.message));
        } else {
          const auto extended = extend_artistic_text_end_to_fit();
          if (!extended.ok) failed_(QString::fromStdString(extended.message));
          sync_text_overlay(); notify_value_preview();
        }
        return true;
      }
      const auto preedit = input->preeditString().toUtf8();
      if (!preedit.isEmpty()) (void)editor_.text.update_ime_composition(
          std::string(preedit.constData(), preedit.size()));
      else if (input->commitString().isEmpty()) (void)editor_.text.cancel_ime_composition();
    } else if (event->type() == QEvent::KeyPress) {
      const auto* key = static_cast<QKeyEvent*>(event);
      if (key->key() == Qt::Key_Escape) {
        if (artistic_text_handle_drag_) {
          cancel_artistic_text_handle_drag();
          text_editor_->setFocus(Qt::OtherFocusReason);
          return true;
        }
        if (editor_.session.text_edit() && !editor_.session.text_edit()->composition.empty()) {
          (void)editor_.text.cancel_ime_composition();
          sync_text_overlay(); text_editor_->setFocus(Qt::OtherFocusReason);
          submit_scene_and_overlays(); changed_(); return true;
        }
        (void)editor_.text.cancel_text_edit();
        text_editor_->hide(); submit_scene_and_overlays(); changed_(); return true;
      }
      if (key->key() == Qt::Key_Z &&
          key->modifiers().testFlag(Qt::ControlModifier) &&
          editor_.session.text_edit() && editor_.session.text_edit()->new_creation) {
        const auto* created = editor_.session.document().find_text(
            editor_.session.text_edit()->owner);
        if (created && created->content.empty()) {
          (void)editor_.text.cancel_text_edit();
          text_editor_->hide();
          submit_scene_and_overlays(); changed_();
          return true;
        }
      }
      if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
          key->modifiers().testFlag(Qt::ControlModifier)) {
        (void)editor_.text.commit_text_edit(); text_editor_->hide();
        submit_scene_and_overlays(); changed_(); return true;
      }
    }
    // Focus may move to typography controls while the evaluated selection remains active.
    return QWidget::eventFilter(watched, event);
  }
  const bool parameter = std::find(parameter_widgets_.begin(), parameter_widgets_.end(),
                                   watched) != parameter_widgets_.end();
  if (!parameter) return QWidget::eventFilter(watched, event);
  if (event->type() == QEvent::FocusIn && !editor_.session.transaction_active()) {
    (void)editor_.session.begin_transaction("Parameter Widget");
  } else if (event->type() == QEvent::FocusOut) {
    finish_parameter_transaction();
  } else if (event->type() == QEvent::MouseButtonRelease) {
    finish_parameter_transaction();
  } else if (event->type() == QEvent::KeyPress &&
             static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    update_overlays(); submit_scene(); changed_(); return true;
  }
  return QWidget::eventFilter(watched, event);
}

void ProductCanvas::finish_parameter_transaction() {
  if (!editor_.session.transaction_active()) return;
  (void)editor_.session.commit_transaction();
  primitive_corner_preview_backup_.reset();
  changed_();
}

void ProductCanvas::sync_text_overlay() {
  if (!editor_.session.text_edit()) { text_editor_->hide(); return; }
  const auto extended = extend_artistic_text_end_to_fit();
  if (!extended.ok) failed_(QString::fromStdString(extended.message));
  const auto* text = editor_.session.document().find_text(editor_.session.text_edit()->owner);
  if (!text) { text_editor_->hide(); return; }
  const auto projection = current_projection();
  const core::DrawItem* draw = nullptr;
  for (const auto& candidate : editor_.frame.scene().items) {
    if (candidate.source == text->id) { draw = &candidate; break; }
  }
  const auto world = editor_.session.document().world_matrix(text->id);
  const auto origin = projection.world_to_view(map_parameter_point_to_world(text->id, {})
      .value_or(world ? transform_point(*world, {}) : text->transform.position));
  const bool projected_text = core::perspective_ancestor(editor_.session.displayed_document(),
      text->id, core::PerspectiveRole::plane).has_value();
  text_editor_->set_external_visuals(projected_text);
  text_editor_->visuals_changed = [this] { update_overlays(); };
  QPointF top_left(origin.x, origin.y - text->size);
  QPointF bottom_right(origin.x + 180.0, origin.y + text->size * 0.45);
  const auto artistic_handles = text->path_binding
      ? artistic_text_handle_layout() : ArtisticTextHandleLayout{};
  if (text->path_binding && artistic_handles.valid &&
      artistic_handles.guide && !artistic_handles.guide->bounds.empty()) {
    // Screen box of the guide's four corners, so a turned view still covers it.
    const auto box = view_bounds_for_world(artistic_handles.guide->bounds);
    const double padding = std::max(24.0, text->size * projection.scale * 1.5);
    top_left = box.topLeft() - QPointF(padding, padding);
    bottom_right = box.bottomRight() + QPointF(padding, padding);
  } else if (draw && text->layout_mode == core::TextLayoutMode::area) {
    const auto box = view_bounds_for_world(draw->transformed_bounds);
    top_left = box.topLeft();
    bottom_right = box.bottomRight();
  } else if (draw && !draw->transformed_bounds.empty()) {
    const auto box = view_bounds_for_world(draw->transformed_bounds);
    const core::Point first{box.left(), box.top()};
    const core::Point last{box.right(), box.bottom()};
    top_left = {first.x - 4.0, first.y - 4.0};
    bottom_right = {std::max(last.x + 12.0, first.x + 120.0),
                    std::max(last.y + 10.0, first.y + text->size * 1.35)};
  }
  QRect edit_rect = QRectF(top_left, bottom_right).normalized().toAlignedRect();
  if (text->layout_mode == core::TextLayoutMode::point) {
    edit_rect.setWidth(std::min(edit_rect.width(), std::max(80, width() - edit_rect.x() - 2)));
    edit_rect.setHeight(std::min(edit_rect.height(), std::max(32, height() - edit_rect.y() - 2)));
    edit_rect.moveLeft(std::clamp(edit_rect.left(), 2, std::max(2, width() - edit_rect.width() - 2)));
    edit_rect.moveTop(std::clamp(edit_rect.top(), 2, std::max(2, height() - edit_rect.height() - 2)));
  } else {
    edit_rect.setWidth(std::max(1, edit_rect.width()));
    edit_rect.setHeight(std::max(1, edit_rect.height()));
  }
  const QPointF editor_view_origin = edit_rect.topLeft();
  edit_rect.moveTopLeft(text_editor_->isWindow() ? mapToGlobal(edit_rect.topLeft())
                                                 : mapTo(text_editor_->parentWidget(), edit_rect.topLeft()));
  text_editor_->setGeometry(edit_rect);
  QFont editor_font(QString::fromStdString(text->font.family));
  editor_font.setPixelSize(std::max(1, qRound(text->size * projection.scale)));
  editor_font.setWeight(static_cast<QFont::Weight>(std::clamp<int>(text->font.weight, 1, 1000)));
  text_editor_->setFont(editor_font);
  const QString content = QString::fromUtf8(
      text->content.data(), static_cast<qsizetype>(text->content.size()));
  if (text_editor_->toPlainText() != content) {
    syncing_text_ = true; text_editor_->setPlainText(content); syncing_text_ = false;
  }
  auto cursor = text_editor_->textCursor();
  cursor.setPosition(utf8_to_utf16_offset(text->content, editor_.session.text_edit()->anchor));
  cursor.setPosition(utf8_to_utf16_offset(text->content, editor_.session.text_edit()->caret),
                     QTextCursor::KeepAnchor);
  syncing_text_ = true; text_editor_->setTextCursor(cursor); syncing_text_ = false;
  std::vector<CanvasTextEditor::GlyphVisual> glyph_visuals;
  std::vector<CanvasTextEditor::CaretVisual> caret_visuals;
  if (draw && draw->text_layout) {
    const auto to_editor_rect = [&](core::Rect local) {
      std::array<core::Point, 4> corners{{
          {local.x, local.y}, {local.x + local.width, local.y},
          {local.x, local.y + local.height}, {local.x + local.width, local.y + local.height}}};
      QRectF result;
      for (std::size_t index = 0; index < corners.size(); ++index) {
        const auto world_point = map_parameter_point_to_world(text->id, corners[index])
            .value_or(core::transform_point(draw->world_matrix, corners[index]));
        const auto view_point = projection.world_to_view(world_point);
        const QPointF editor_point(view_point.x - editor_view_origin.x(),
                                   view_point.y - editor_view_origin.y());
        if (index == 0) result = QRectF(editor_point, QSizeF{});
        else result = result.united(QRectF(editor_point, QSizeF{}));
      }
      return result.normalized();
    };
    const auto to_editor_point = [&](core::Point local) {
      const auto world_point = map_parameter_point_to_world(text->id, local)
          .value_or(core::transform_point(draw->world_matrix, local));
      const auto view_point = projection.world_to_view(world_point);
      return QPointF(view_point.x - editor_view_origin.x(),
                     view_point.y - editor_view_origin.y());
    };
    const auto to_editor_path = [&](const core::CanonicalPath& source) {
      QPainterPath result;
      const auto mapping = projected_text ? core::perspective_object_mapping(
          editor_.session.displayed_document(), text->id) : std::nullopt;
      const auto projected = mapping ? core::project_perspective_path(
          std::make_shared<const core::CanonicalPath>(source), *mapping) : nullptr;
      for (const auto& element : (projected ? *projected : source).elements) {
        const auto point = [&](std::size_t index) {
          if (projected) {
            const auto view = projection.world_to_view(element.points[index]);
            return QPointF(view.x - editor_view_origin.x(), view.y - editor_view_origin.y());
          }
          return to_editor_point(element.points[index]);
        };
        switch (element.verb) {
          case core::PathVerb::move: result.moveTo(point(0)); break;
          case core::PathVerb::line: result.lineTo(point(0)); break;
          case core::PathVerb::quadratic:
            result.quadTo(point(0), point(1)); break;
          case core::PathVerb::cubic:
            result.cubicTo(point(0), point(1), point(2)); break;
          case core::PathVerb::close: result.closeSubpath(); break;
        }
      }
      result.setFillRule(source.fill_rule == core::FillRule::even_odd
                             ? Qt::OddEvenFill : Qt::WindingFill);
      QPainterPathStroker halo;
      halo.setWidth(6.0);
      halo.setCapStyle(Qt::RoundCap);
      halo.setJoinStyle(Qt::RoundJoin);
      return result.united(halo.createStroke(result));
    };
    const auto to_editor_quad = [&](core::Rect rect) {
      QPainterPath result;
      result.moveTo(to_editor_point({rect.x, rect.y}));
      result.lineTo(to_editor_point({rect.x + rect.width, rect.y}));
      result.lineTo(to_editor_point({rect.x + rect.width, rect.y + rect.height}));
      result.lineTo(to_editor_point({rect.x, rect.y + rect.height}));
      result.closeSubpath();
      return result;
    };
    const auto& layout = *draw->text_layout;
    for (const auto& glyph : layout.glyphs) {
      const auto line = std::ranges::find_if(layout.lines, [&](const auto& candidate) {
        return glyph.byte_start >= candidate.byte_start && glyph.byte_start < candidate.byte_end;
      });
      if (line == layout.lines.end()) continue;
      const int start = utf8_to_utf16_offset(text->content, glyph.byte_start);
      const int end = utf8_to_utf16_offset(text->content, glyph.byte_end);
      const QRectF glyph_area = glyph.on_path && glyph.outline
          ? to_editor_rect(glyph.outline->bounds)
          : to_editor_rect({glyph.position.x,
                line->baseline - line->ascent,
                std::max(1.0, std::abs(glyph.advance)),
                line->ascent + line->descent});
      glyph_visuals.push_back({
          start, end, glyph_area,
          glyph.on_path && glyph.outline
              ? to_editor_path(*glyph.outline) : projected_text
                  ? to_editor_quad({glyph.position.x, line->baseline - line->ascent,
                        std::max(1.0, std::abs(glyph.advance)), line->ascent + line->descent})
                  : QPainterPath{}});
      QRectF start_caret;
      QRectF end_caret;
      QLineF start_line;
      QLineF end_line;
      if (glyph.on_path) {
        const auto metrics = glyph.caret_metrics.value_or(core::Point{line->ascent, line->descent});
        const auto caret_for = [&](core::Point origin) {
          const QPointF first = to_editor_point({
              origin.x - glyph.normal.x * metrics.x,
              origin.y - glyph.normal.y * metrics.x});
          const QPointF last = to_editor_point({
              origin.x + glyph.normal.x * metrics.y,
              origin.y + glyph.normal.y * metrics.y});
          QRectF rect(first, last);
          rect = rect.normalized().adjusted(-1.0, -1.0, 1.0, 1.0);
          if (rect.width() < 2.0) rect.setWidth(2.0);
          if (rect.height() < 2.0) rect.setHeight(2.0);
          return std::pair{rect, QLineF(first, last)};
        };
        auto start_visual = caret_for(glyph.position);
        start_caret = start_visual.first;
        start_line = start_visual.second;
        const core::Point end_origin{
            glyph.position.x + glyph.tangent.x * glyph.advance,
            glyph.position.y + glyph.tangent.y * glyph.advance};
        auto end_visual = caret_for(end_origin);
        end_caret = end_visual.first;
        end_line = end_visual.second;
      } else {
        start_caret = to_editor_rect({glyph.position.x,
            line->baseline - line->ascent, 0.8,
            line->ascent + line->descent});
        end_caret = to_editor_rect({glyph.position.x + glyph.advance,
            line->baseline - line->ascent, 0.8,
            line->ascent + line->descent});
        start_line = QLineF(to_editor_point({glyph.position.x, line->baseline - line->ascent}),
                            to_editor_point({glyph.position.x, line->baseline + line->descent}));
        end_line = QLineF(to_editor_point({glyph.position.x + glyph.advance, line->baseline - line->ascent}),
                          to_editor_point({glyph.position.x + glyph.advance, line->baseline + line->descent}));
      }
      start_caret.setWidth(std::max(2.0, start_caret.width()));
      end_caret.setWidth(std::max(2.0, end_caret.width()));
      caret_visuals.push_back({start, start_caret, start_line});
      caret_visuals.push_back({end, end_caret, end_line});
    }
    if (layout.glyphs.empty() && text->path_binding &&
        artistic_handles.valid) {
      const auto start = projection.world_to_view(artistic_handles.start);
      const QPointF local{start.x - editor_view_origin.x(),
                          start.y - editor_view_origin.y()};
      const double ascent = std::max(12.0, text->size * projection.scale);
      caret_visuals.push_back({0, QRectF(local.x() - 1.0,
                                         local.y() - ascent,
                                         3.0, ascent * 1.3)});
    } else if (layout.glyphs.empty() && !layout.lines.empty()) {
      const auto& line = layout.lines.front();
      QRectF empty_caret = to_editor_rect(
          {0.0, line.baseline - line.ascent, 0.8, line.ascent + line.descent});
      empty_caret.setWidth(std::max(2.0, empty_caret.width()));
      caret_visuals.push_back({0, empty_caret,
          QLineF(to_editor_point({0, line.baseline - line.ascent}),
                 to_editor_point({0, line.baseline + line.descent}))});
    } else if (layout.glyphs.empty() && text->layout_mode == core::TextLayoutMode::area) {
      QRectF empty_caret = to_editor_rect(
          {0.0, 0.0, 0.8, std::min(text->frame_height,
                                   std::max(1.0, text->size * text->leading))});
      empty_caret.setWidth(std::max(2.0, empty_caret.width()));
      caret_visuals.push_back({0, empty_caret,
          QLineF(to_editor_point({0, 0}), to_editor_point({0, std::min(text->frame_height,
              std::max(1.0, text->size * text->leading))}))});
    }
  }
  text_editor_->set_evaluated_layout(std::move(glyph_visuals), std::move(caret_visuals));
  text_editor_->show(); text_editor_->raise();
}

}  // namespace vecto::ui::windows
