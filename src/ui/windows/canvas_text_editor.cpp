#include "canvas_text_editor.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

CanvasTextEditor::CanvasTextEditor() {
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
  setAttribute(Qt::WA_TranslucentBackground, true);
  setAttribute(Qt::WA_NativeWindow, true);
  setObjectName(QStringLiteral("canvasTextEditor"));
  setAccessibleName(QStringLiteral("In-place Unicode text editor"));
  setAcceptDrops(false);
  setCursorWidth(2);
  setMouseTracking(true);
  viewport()->setMouseTracking(true);
  caret_timer_.setTimerType(Qt::CoarseTimer);
  connect(&caret_timer_, &QTimer::timeout, this, [this] {
    caret_visible_ = !caret_visible_;
    viewport()->update();
    if (external_visuals_ && visuals_changed) visuals_changed();
  });
  connect(this, &QPlainTextEdit::cursorPositionChanged, this,
          [this] { restart_caret_blink(); });
  setLineWrapMode(QPlainTextEdit::NoWrap);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setStyleSheet(QStringLiteral(
      "QPlainTextEdit{background:transparent;border:0;padding:0;}"
      "QPlainTextEdit QWidget{background:transparent;}"));
  hide();
}

void CanvasTextEditor::set_evaluated_layout(std::vector<GlyphVisual> glyphs,
                          std::vector<CaretVisual> carets) {
  glyphs_ = std::move(glyphs);
  carets_ = std::move(carets);
  viewport()->update();
}

auto CanvasTextEditor::evaluated_glyphs() const noexcept -> const std::vector<GlyphVisual>& {
return glyphs_;
}

auto CanvasTextEditor::evaluated_carets() const noexcept -> const std::vector<CaretVisual>& { return carets_; }

void CanvasTextEditor::set_external_visuals(bool enabled) { external_visuals_ = enabled; }

bool CanvasTextEditor::external_visuals() const noexcept { return external_visuals_; }

bool CanvasTextEditor::caret_visible() const noexcept { return hasFocus() && caret_visible_; }

bool CanvasTextEditor::selection_highlight_visible() const noexcept { return selection_highlight_visible_; }

QVariant CanvasTextEditor::inputMethodQuery(Qt::InputMethodQuery query) const {
  if (query == Qt::ImCursorRectangle && !carets_.empty()) {
    const auto caret = std::ranges::find_if(carets_, [&](const CaretVisual& value) {
      return value.utf16_position == textCursor().position();
    });
    if (caret != carets_.end()) return caret->area;
  }
  return QPlainTextEdit::inputMethodQuery(query);
}

void CanvasTextEditor::set_selection_highlight_visible(bool visible) {
  if (selection_highlight_visible_ == visible) return;
  selection_highlight_visible_ = visible;
  viewport()->update();
  if (external_visuals_ && visuals_changed) visuals_changed();
}

void CanvasTextEditor::set_handle_drag_callbacks(
    std::function<bool(QPointF)> press,
    std::function<void(QPointF)> move,
    std::function<void(QPointF)> release,
    std::function<void(std::optional<QPointF>)> hover) {
  handle_press_ = std::move(press);
  handle_move_ = std::move(move);
  handle_release_ = std::move(release);
  handle_hover_ = std::move(hover);
}

void CanvasTextEditor::contextMenuEvent(QContextMenuEvent* event) {
  std::unique_ptr<QMenu> menu(createStandardContextMenu());
  if (extend_context_menu) extend_context_menu(*menu);
  menu->exec(event->globalPos());
  event->accept();
}

void CanvasTextEditor::mousePressEvent(QMouseEvent* event) {
  const bool handle = event->button() == Qt::LeftButton && handle_press_ &&
      handle_press_(event->globalPosition());
  if (handle) {
    forwarding_handle_drag_ = true;
    event->accept();
    return;
  }
  if (event->button() != Qt::LeftButton || carets_.empty()) {
    QPlainTextEdit::mousePressEvent(event);
    return;
  }
  setFocus(Qt::MouseFocusReason);
  QTextCursor cursor = textCursor();
  cursor.setPosition(nearest_caret(event->position()));
  setTextCursor(cursor);
  selecting_ = true;
  event->accept();
}

void CanvasTextEditor::mouseMoveEvent(QMouseEvent* event) {
  if (forwarding_handle_drag_) {
    if (handle_move_) handle_move_(event->globalPosition());
    event->accept();
    return;
  }
  if (!selecting_ || !event->buttons().testFlag(Qt::LeftButton)) {
    QPlainTextEdit::mouseMoveEvent(event);
    if (handle_hover_) handle_hover_(event->globalPosition());
    return;
  }
  QTextCursor cursor = textCursor();
  cursor.setPosition(nearest_caret(event->position()), QTextCursor::KeepAnchor);
  setTextCursor(cursor);
  event->accept();
}

void CanvasTextEditor::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && forwarding_handle_drag_) {
    forwarding_handle_drag_ = false;
    if (handle_release_) handle_release_(event->globalPosition());
    event->accept();
    return;
  }
  if (event->button() == Qt::LeftButton && selecting_) {
    QTextCursor cursor = textCursor();
    cursor.setPosition(nearest_caret(event->position()), QTextCursor::KeepAnchor);
    setTextCursor(cursor);
    selecting_ = false;
    event->accept();
    return;
  }
  QPlainTextEdit::mouseReleaseEvent(event);
}

void CanvasTextEditor::leaveEvent(QEvent* event) {
  if (!forwarding_handle_drag_ && handle_hover_) handle_hover_(std::nullopt);
  QPlainTextEdit::leaveEvent(event);
}

void CanvasTextEditor::focusInEvent(QFocusEvent* event) {
  QPlainTextEdit::focusInEvent(event);
  restart_caret_blink();
}

void CanvasTextEditor::focusOutEvent(QFocusEvent* event) {
  if (forwarding_handle_drag_) {
    forwarding_handle_drag_ = false;
    if (handle_release_)
      handle_release_(QPointF(vecto::ui::TabletInput::cursor_position()));
  }
  selecting_ = false;
  caret_timer_.stop();
  caret_visible_ = false;
  viewport()->update();
  QPlainTextEdit::focusOutEvent(event);
}

void CanvasTextEditor::mouseDoubleClickEvent(QMouseEvent* event) {
  const auto glyph = std::ranges::find_if(glyphs_, [&](const GlyphVisual& candidate) {
    return candidate.area.contains(event->position());
  });
  if (event->button() == Qt::LeftButton && glyph != glyphs_.end()) {
    QTextCursor cursor = textCursor();
    cursor.setPosition(glyph->utf16_start);
    (void)cursor.movePosition(QTextCursor::StartOfWord);
    (void)cursor.movePosition(QTextCursor::EndOfWord, QTextCursor::KeepAnchor);
    if (!cursor.hasSelection()) {
      cursor.setPosition(glyph->utf16_start);
      cursor.setPosition(glyph->utf16_end, QTextCursor::KeepAnchor);
    }
    setTextCursor(cursor);
    event->accept();
    return;
  }
  QPlainTextEdit::mouseDoubleClickEvent(event);
}

void CanvasTextEditor::paintEvent(QPaintEvent* event) {
  QPainter painter(viewport());
  painter.setCompositionMode(QPainter::CompositionMode_Source);
  // A fully transparent pixel in a layered Windows tool window is also transparent
  // to hit testing. Keep an effectively invisible alpha-one input surface so clicks
  // between glyphs reach the editor instead of falling through to the DComp canvas.
  painter.fillRect(event->rect(), QColor(0, 0, 0, 1));
  if (external_visuals_) return;
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(240, 145, 68, 165));
  const QTextCursor cursor = textCursor();
  const int selection_start = cursor.selectionStart();
  const int selection_end = cursor.selectionEnd();
  // Formatting previews hide the highlight without changing the range.
  // A completed adjustment restores it even when the control retains focus.
  if (selection_highlight_visible_ && selection_start != selection_end) {
    std::vector<QRectF> selected;
    for (const auto& glyph : glyphs_) {
      if (glyph.utf16_end <= selection_start ||
          glyph.utf16_start >= selection_end)
        continue;
      if (!glyph.deformed_highlight.isEmpty())
        painter.drawPath(glyph.deformed_highlight);
      else
        selected.push_back(glyph.area);
    }
    std::ranges::sort(selected, [](const QRectF& left, const QRectF& right) {
      if (std::abs(left.center().y() - right.center().y()) > 2.0)
        return left.center().y() < right.center().y();
      return left.left() < right.left();
    });
    std::vector<QRectF> line_highlights;
    for (const auto& area : selected) {
      if (!line_highlights.empty()) {
        auto& current = line_highlights.back();
        const double overlap = std::min(current.bottom(), area.bottom()) -
                               std::max(current.top(), area.top());
        if (overlap >= std::min(current.height(), area.height()) * 0.5 &&
            area.left() <= current.right() + 6.0) {
          current = current.united(area);
          continue;
        }
      }
      line_highlights.push_back(area);
    }
    for (const auto& area : line_highlights) painter.drawRect(area);
  }
  if (hasFocus() && caret_visible_) {
    painter.setBrush(QColor(24, 24, 24));
    const int position = cursor.position();
    const auto caret = std::ranges::find_if(carets_, [&](const CaretVisual& candidate) {
      return candidate.utf16_position == position;
    });
    if (caret != carets_.end()) {
      painter.setRenderHint(QPainter::Antialiasing, true);
      QPen caret_pen(QColor(24, 24, 24));
      caret_pen.setWidthF(1.0);
      caret_pen.setCosmetic(true);
      caret_pen.setCapStyle(Qt::FlatCap);
      painter.setPen(caret_pen);
      painter.setBrush(Qt::NoBrush);
      const QLineF line = caret->line.isNull()
          ? QLineF(caret->area.center().x(), caret->area.top(),
                   caret->area.center().x(), caret->area.bottom())
          : caret->line;
      painter.drawLine(line);
    }
  }
}

void CanvasTextEditor::restart_caret_blink() {
  caret_visible_ = true;
  const int flash_time = QApplication::cursorFlashTime();
  if (hasFocus() && flash_time > 0) {
    caret_timer_.setInterval(std::max(100, flash_time / 2));
    caret_timer_.start();
  } else {
    caret_timer_.stop();
  }
  viewport()->update();
}

int CanvasTextEditor::nearest_caret(QPointF point) const noexcept {
const auto closest = std::ranges::min_element(carets_, {}, [&](const CaretVisual& caret) {
const QPointF delta = caret.area.center() - point;
return delta.x() * delta.x() + delta.y() * delta.y();
});
return closest == carets_.end() ? 0 : closest->utf16_position;
}

}  // namespace vecto::ui::windows
