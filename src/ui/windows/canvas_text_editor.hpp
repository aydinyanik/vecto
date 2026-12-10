#pragma once

#include <QtGui/QCursor>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QMouseEvent>
#include <QtGui/QContextMenuEvent>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::ui::windows {

// Input remains delegated to QTextDocument, but its surrogate glyphs are never painted.
// Selection and caret geometry are supplied from the application's evaluated glyph layout
// so the editing affordance overlays the authoritative Skia text rather than duplicating it.
class CanvasTextEditor final : public QPlainTextEdit {
 public:
  struct GlyphVisual final {
    int utf16_start{};
    int utf16_end{};
    QRectF area;
    QPainterPath deformed_highlight;
  };
  struct CaretVisual final {
    int utf16_position{};
    QRectF area;
    QLineF line;
  };

  CanvasTextEditor();

  void set_evaluated_layout(std::vector<GlyphVisual> glyphs,
                            std::vector<CaretVisual> carets);
  [[nodiscard]] const std::vector<GlyphVisual>& evaluated_glyphs() const noexcept;
  [[nodiscard]] const std::vector<CaretVisual>& evaluated_carets() const noexcept;
  void set_external_visuals(bool enabled);
  [[nodiscard]] bool external_visuals() const noexcept;
  [[nodiscard]] bool caret_visible() const noexcept;
  [[nodiscard]] bool selection_highlight_visible() const noexcept;
  std::function<void()> visuals_changed;
  QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
  void set_selection_highlight_visible(bool visible);
  void set_handle_drag_callbacks(
      std::function<bool(QPointF)> press,
      std::function<void(QPointF)> move,
      std::function<void(QPointF)> release,
      std::function<void(std::optional<QPointF>)> hover);

  std::function<void(QMenu&)> extend_context_menu;

 protected:
  void contextMenuEvent(QContextMenuEvent* event) override;

  void mousePressEvent(QMouseEvent* event) override;

  void mouseMoveEvent(QMouseEvent* event) override;

  void mouseReleaseEvent(QMouseEvent* event) override;

  void leaveEvent(QEvent* event) override;

  void focusInEvent(QFocusEvent* event) override;

  void focusOutEvent(QFocusEvent* event) override;

  void mouseDoubleClickEvent(QMouseEvent* event) override;

  void paintEvent(QPaintEvent* event) override;

 private:
  void restart_caret_blink();

  [[nodiscard]] int nearest_caret(QPointF point) const noexcept;

  std::vector<GlyphVisual> glyphs_;
  std::vector<CaretVisual> carets_;
  std::function<bool(QPointF)> handle_press_;
  std::function<void(QPointF)> handle_move_;
  std::function<void(QPointF)> handle_release_;
  std::function<void(std::optional<QPointF>)> handle_hover_;
  QTimer caret_timer_;
  bool caret_visible_{true};
  bool external_visuals_{};
  bool selection_highlight_visible_{true};
  bool selecting_{};
  bool forwarding_handle_drag_{};
};

}  // namespace vecto::ui::windows
