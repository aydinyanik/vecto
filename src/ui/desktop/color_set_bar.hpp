#pragma once
// Color Sets bar (docs/features/color-sets.md): the loose color and every set of the
// Paint Brush, on the left of the actions bar below the canvas. Click paints with a
// color, Shift adds/removes, dragging reorders, dragging off removes, and Ctrl-drag
// moves a whole set (off: delete; onto the Swatches panel: a swatch group).

#include <QtWidgets/QWidget>

#include <optional>
#include <vector>

namespace vecto_desktop {

class DesktopShell;

class ColorSetBar final : public QWidget {
 public:
  ColorSetBar(DesktopShell& shell, QWidget* parent);

  [[nodiscard]] QSize sizeHint() const override;
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  // A chip: the loose color (set -1) or color `index` of set `set`.
  struct Chip final {
    int set{-1};
    int index{};
    QRect rect;
    friend bool operator==(const Chip&, const Chip&) = default;
  };
  // Where a dragged chip lands: before color `index` of `set`, or onto it (`replace`).
  struct DropTarget final {
    int set{};
    int index{};
    bool replace{};
    friend bool operator==(const DropTarget&, const DropTarget&) = default;
  };

  // `clip` drops the sets past the bar's current width (painting and hit testing).
  [[nodiscard]] std::vector<Chip> layout(bool clip = true) const;
  [[nodiscard]] std::vector<QRect> group_rects(const std::vector<Chip>& chips) const;
  [[nodiscard]] std::optional<Chip> chip_at(QPoint point) const;
  [[nodiscard]] std::optional<DropTarget> drop_target(QPoint point, int source_set) const;
  void set_hovered(std::optional<Chip> chip);
  void click(const Chip& chip, Qt::KeyboardModifiers modifiers);
  void start_drag(const Chip& chip, bool whole_set);
  void report(const QString& message);
  void changed();

  DesktopShell& shell_;
  std::optional<Chip> hovered_, pressed_;
  QPoint press_position_;
  Qt::KeyboardModifiers press_modifiers_;
  std::optional<DropTarget> drop_;
};

}  // namespace vecto_desktop
