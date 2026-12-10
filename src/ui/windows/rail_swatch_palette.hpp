#pragma once

#include "swatch_chip_grid.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QFrame>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>

#include <optional>

namespace vecto::ui::windows {

class SwatchesPanel;

// SWATCH-002 rail mini palette: a mini swatch button below the last tool of the
// left tool rail. Hovering (or clicking) opens a flyout (flat Recent Colors and
// Linked Colors lists) for
// click-to-apply with panel-style hover preview. A sampler drag entering the
// button spring-loads the flyout immediately; while sampling over the flyout,
// chips resolve by identity (authored value and swatch id), never by screen
// pixels. The flyout closes once the pointer leaves both button and flyout.
class RailSwatchPalette final : public QToolButton {
 public:
  RailSwatchPalette(core::EditorServices& editor, SwatchesPanel& panel, QWidget* parent = nullptr);
  ~RailSwatchPalette() override;
  void openFlyout();
  void closeFlyout();
  [[nodiscard]] bool flyoutOpen() const noexcept;
  // Linked Colors (Global/Spot document swatches).
  [[nodiscard]] SwatchChipGrid* flyoutGrid() const noexcept { return grid_; }
  [[nodiscard]] SwatchChipGrid* recentGrid() const noexcept { return recent_grid_; }
  // Sampler drag at a global point: spring-loads over the button and returns
  // the flyout chip under the pointer (highlighted).
  std::optional<SwatchChip> trackSample(QPoint global);
  void endSample();

 protected:
  void paintEvent(QPaintEvent* event) override;
  // Hovering opens the flyout, like the rail's tool flyouts.
  void enterEvent(QEnterEvent* event) override;

 private:
  void rebuild_chips();
  SwatchChipGrid* make_grid(QWidget* flyout, const QString& name);
  void check_pointer();
  [[nodiscard]] bool pointer_inside(QPoint global) const;

  core::EditorServices& editor_;
  SwatchesPanel& panel_;
  QPointer<QFrame> flyout_;
  SwatchChipGrid* recent_grid_{};
  SwatchChipGrid* grid_{};
  QLabel* recent_label_{};
  QLabel* linked_label_{};
  QTimer leave_timer_;
  bool sampling_{};
};

}  // namespace vecto::ui::windows
