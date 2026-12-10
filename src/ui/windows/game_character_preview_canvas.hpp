#pragma once
// GAME-041: the Game Preview's view (game_character_preview_page.hpp). It shows the renderer adapter's
// picture (skia_game_character_preview.hpp, drawn on the CPU: the Export Game Character window is a
// translucent frameless dialog, inside which a native GPU canvas cannot present). Wheel zooms about
// the pointer, drag pans, double-click (or F) fits: the canvas gestures. PREVIEW-POLISH: the 3D
// views' Zoom (Dolly) and Pan buttons at the top right zoom and pan by dragging, as there. The view
// is navigation state only: never saved, keyed or reachable through the bridge.
#include "../../renderer/skia_game_character_preview.hpp"

#include <QtGui/QImage>
#include <QtWidgets/QWidget>

#include <optional>

namespace vecto::ui::windows {

class GameCharacterPreviewCanvas final : public QWidget {
 public:
  explicit GameCharacterPreviewCanvas(QWidget* parent);

  // The picture to show (its view transform is the canvas's own); empty clears the view.
  void set_input(std::optional<renderer::GameCharacterPreviewInput> input);
  // Fits `bounds` (character space) into the view, with padding; later pictures keep the view.
  void fit(core::Rect bounds);
  // New bounds to fit: fitted now unless the view was zoomed or panned since it last fitted.
  void set_fit_bounds(core::Rect bounds);

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void changeEvent(QEvent*) override;
  void wheelEvent(QWheelEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;

 private:
  void refresh();
  // Draws the picture at the view's size now, when it has none of that size.
  void render_picture();
  // The Zoom and Pan buttons, in the 3D Preview's places down the right edge; none in a small view.
  [[nodiscard]] std::optional<core::ViewOrientationGizmo> view_buttons() const;
  [[nodiscard]] core::SpatialViewControl button_at(QPointF point) const;
  void hover_button(core::SpatialViewControl control);
  void refresh_buttons();
  [[nodiscard]] QCursor idle_cursor() const;

  std::optional<renderer::GameCharacterPreviewInput> input_;
  QImage image_;    // the last rendered picture; null when it must be drawn again
  QImage buttons_;  // the buttons' picture; null when it must be drawn again
  core::Rect fit_bounds_{};
  bool fitted_{};
  bool moved_{};  // zoomed or panned since the last fit
  double scale_{1};
  core::Point offset_{};
  std::optional<QPointF> drag_;
  Qt::MouseButton drag_mouse_{Qt::NoButton};
  core::SpatialViewControl hover_button_{};
  core::SpatialViewControl drag_button_{};
  QPointF drag_origin_;
  double drag_scale_{1};
  core::Point drag_offset_{};
};

}  // namespace vecto::ui::windows
