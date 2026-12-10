#pragma once
// The Color Mixer's paint surface (docs/features/color-mixer.md): click picks,
// Alt-click/drag samples continuously, drag mixes the brush ink in, Shift-drag
// smears, the wheel sizes the mixer brush, and color drags drop a dab. Grid and
// value views draw the same paint. It never takes keyboard focus, so the
// canvas keeps its keys (hold C samples anywhere, including here).
#include "vecto/application/color_mixer.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QMimeData>
#include <QtGui/QImage>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>

namespace vecto_desktop {

class ColorMixerStrip final : public QWidget {
 public:
  struct Callbacks final {
    std::function<vecto::core::Color()> ink;
    // A picked color, with the document swatch of a Make Swatch pin. `final`
    // is false while an Alt-drag is still sampling.
    std::function<void(vecto::core::Color, vecto::core::Uuid, bool final)> pick;
    // Shift+click without a drag: add the color to the Paint Brush's Color Set, or
    // remove it (docs/features/color-sets.md). Shift-drag still smears.
    std::function<void(vecto::core::Color, vecto::core::Uuid)> toggle_color_set;
    // The mixer changed (autosave and button states).
    std::function<void()> changed;
    std::function<std::optional<vecto::core::Color>(const QMimeData*)> dropped_color;
    // Right-click; `cell` is the grid cell (column, row) in grid view.
    std::function<void(QPoint global, std::optional<std::pair<int, int>> cell)> context_menu;
    // Tooltip text for a pin's swatch (its name), empty without one.
    std::function<QString(const vecto::core::Uuid&)> swatch_name;
  };

  ColorMixerStrip(vecto::application::ColorMixer& mixer, Callbacks callbacks, QWidget* parent);

  // The grid cell under a widget point in grid view.
  [[nodiscard]] std::optional<std::pair<int, int>> cell_at(QPointF position) const;
  // Repaints after the mixer changed outside the strip.
  void refresh() { update(); }

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void tabletEvent(QTabletEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  bool event(QEvent* event) override;

 private:
  [[nodiscard]] vecto::core::Point surface_point(QPointF position) const;
  [[nodiscard]] QRect cell_rect(int column, int row) const;
  void press(QPointF position, Qt::KeyboardModifiers modifiers, double pressure);
  void move(QPointF position, double pressure);
  void release(QPointF position);
  void pick_at(QPointF position, bool final, bool toggle_color_set = false);
  [[nodiscard]] double seconds() const { return double(clock_.nsecsElapsed()) * 1e-9; }

  vecto::application::ColorMixer& mixer_;
  Callbacks callbacks_;
  enum class Drag { none, pending, painting, sampling };
  Drag drag_{Drag::none};
  bool smear_{}, tablet_{};
  QPointF press_position_;
  std::optional<QPointF> hover_;
  QElapsedTimer clock_;
  QImage image_;
  std::uint64_t image_revision_{};
  bool image_value_{};
};

}  // namespace vecto_desktop
