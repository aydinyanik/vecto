#pragma once
#include "drawing_hover_preview.hpp"
#include "drawing_thumbnails.hpp"
#include "timeline_waveform.hpp"
#include "xsheet_header.hpp"
#include "xsheet_layout.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtGui/QPixmap>
#include <QtWidgets/QAbstractScrollArea>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <vector>

class QMenu;

namespace vecto::ui::windows {
class XsheetCellEditor;
class XsheetSelectionBar;
class XsheetNoteColumn;

// Vertical exposure sheet over the Dope Sheet's assignments (docs/features/painting-and-animation.md section 6).
class XsheetView final : public QAbstractScrollArea {
 public:
  struct Actions {
    std::function<void(core::ActionResult)> command;
    std::function<void(QMenu&)> drawing_menu;
    std::function<void(std::int32_t delta)> move_selection;
    // A label color picked here, shown by the Dope Sheet too.
    std::function<void(const std::vector<core::Uuid>&, QColor)> label_color;
  };
  XsheetView(core::EditorServices& editor, Actions actions, QWidget* parent);
  void refresh();

 protected:
  bool event(QEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void scrollContentsBy(int dx, int dy) override;

 private:
  using Kind = XsheetKind;
  using Column = XsheetColumn;
  // Columns are rebuilt on every refresh, so a cell keeps its column's identity.
  struct Cell {
    std::size_t column{};
    std::int32_t frame{};
    Kind kind{};
    core::Uuid owner;
  };
  // Dragging a cell's grip moves the selected exposures in time; Alt copies them.
  struct Grip {
    Cell cell;
    std::int32_t delta{};
    bool started{}, copy{};  // Alt when the drag started decides copy or move for all of it
  };
  // Dragging a hold's bottom edge moves its boundary with the next hold.
  struct Edge {
    Cell cell;
    std::int32_t start{}, end{}, delta{};
  };
  [[nodiscard]] std::optional<std::size_t> column_at_x(double x) const;
  void finish_column_drag();
  [[nodiscard]] std::optional<Cell> cell_at(QPointF point) const;
  [[nodiscard]] Cell cell(std::size_t column, std::int32_t frame) const;
  [[nodiscard]] QRectF cell_rect(const Cell& cell) const;
  [[nodiscard]] double row_y(double frame) const;
  [[nodiscard]] double frame_at(double y) const;
  [[nodiscard]] std::optional<core::DrawingExposure> exposure_at(const Cell& cell) const;
  [[nodiscard]] bool selected(const Cell& cell) const;
  [[nodiscard]] bool grip_at(const Cell& cell, QPointF point) const;
  [[nodiscard]] bool edge_at(const Cell& cell, QPointF point) const;
  void select_exposure_at(const Cell& cell);
  void update_scroll_ranges();
  void show_column(std::size_t column);
  struct Palette;
  void paint_cells(QPainter& painter, const Palette& colors, std::int32_t first, std::int32_t last);
  void paint_frame_labels(QPainter& painter, const Palette& colors, int second, std::int32_t first, std::int32_t last);
  void paint_grip(QPainter& painter, const Palette& colors, const Cell& cell);
  void select_rectangle(Cell a, Cell b, bool add);
  void drag_select(QPointF point, Qt::KeyboardModifiers modifiers);
  void press_cell(Cell cell, Qt::KeyboardModifiers modifiers);
  void focus_layer(const core::Uuid& layer, std::int32_t frame);
  void set_cursor(std::optional<Cell> cell);
  void move_cursor(std::int32_t frames, int columns);
  void jump(std::int32_t frame);
  void place_editors();
  bool field_key(QKeyEvent* event);

  core::EditorServices& editor_;
  Actions actions_;
  TimelineWaveform waveform_;
  DrawingThumbnails thumbnails_;
  // Smaller than the Dope Sheet's, and left of the pointer, away from the selection bar.
  DrawingHoverPreview preview_{thumbnails_, DrawingThumbnails::kMedium, DrawingHoverPreview::Side::left};
  XsheetCellEditor* cell_editor_{};
  XsheetSelectionBar* bar_{};
  XsheetNoteColumn* notes_{};
  std::vector<Column> columns_;
  std::optional<Cell> cursor_, press_, hover_;
  std::vector<core::DrawingExposureRef> press_selection_;
  std::optional<Grip> grip_;
  std::optional<Edge> edge_;
  std::optional<XsheetColumnDrag> column_drag_;
  XsheetColumns column_cache_;
  std::uint64_t columns_generation_{};
  std::int32_t shown_frame_{};
  QPixmap grip_icon_;
  QColor grip_color_;
};

}  // namespace vecto::ui::windows
