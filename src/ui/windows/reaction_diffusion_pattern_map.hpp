#pragma once

#include "vecto/core/reaction_diffusion.hpp"

#include <QtGui/QImage>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>

namespace vecto::ui::windows {

// Pattern A and B on the Reaction Diffusion pattern map: Feed upward, Kill across
// the living band. The background shows the CPU reference of each pattern; it is
// computed once per session in the background and tinted with the current theme.
// Presentation only: the owner runs the edit transaction through the callbacks.
class ReactionDiffusionPatternMap final : public QWidget {
 public:
  enum class Ring { a, b };
  struct Callbacks final {
    std::function<bool(Ring)> begin;
    std::function<void(Ring, core::ReactionDiffusionMapPoint)> preview;
    std::function<void()> commit;
    std::function<void()> cancel;
  };

  explicit ReactionDiffusionPatternMap(Callbacks callbacks, QWidget* parent = nullptr);

  // nullopt: mixed across the selection; that ring is not drawn.
  void setPoints(std::optional<core::ReactionDiffusionMapPoint> a,
      std::optional<core::ReactionDiffusionMapPoint> b);
  [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }
  // Widget position of a map point, for automation and tests.
  [[nodiscard]] QPointF widgetPoint(core::ReactionDiffusionMapPoint point) const;

  [[nodiscard]] QSize sizeHint() const override;
  [[nodiscard]] bool hasHeightForWidth() const override { return true; }
  [[nodiscard]] int heightForWidth(int width) const override;

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void changeEvent(QEvent*) override;

 private:
  [[nodiscard]] QRectF mapRect() const;
  [[nodiscard]] core::ReactionDiffusionMapPoint mapPoint(QPointF position) const;
  void tint();

  Callbacks callbacks_;
  std::optional<core::ReactionDiffusionMapPoint> a_, b_;
  std::optional<Ring> drag_;
  QImage tinted_;
  bool tint_dirty_{true};
};

} // namespace vecto::ui::windows
