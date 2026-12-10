#pragma once

#include "vecto/core/editor_types.hpp"
#include "ui_icons.hpp"
#include <QtGui/QFontMetrics>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <array>
#include <functional>
#include <utility>

namespace vecto::ui::windows {

class CanvasModeSwitch final : public QWidget {
 public:
  CanvasModeSwitch(core::EditorServices& editor, std::function<void()> changed,
                   QWidget* parent = nullptr);

  void set_mode_applicability(bool box, bool handles);
  // Selected Mask objects switch Transform | Mask (MaskCommands::mask_mode) instead
  // of the box and parameter Handles.
  void set_mask_selection(bool masks);
  // Images, video and Paint Layers have no Shape mode: the box is always Transform, without the dropdown.
  void set_transform_only(bool transform_only);
  void set_editing_active(bool active) { editing_active_ = active; update(); }

  void sync();

 protected:
  void changeEvent(QEvent* event) override;

  void paintEvent(QPaintEvent*) override;

  void mousePressEvent(QMouseEvent* event) override;

  void keyPressEvent(QKeyEvent* event) override;

 private:
  [[nodiscard]] QString box_label() const;
  [[nodiscard]] QFont label_font() const;
  void update_layout();
  void open_menu();
  void choose_resize(core::CanvasResizeMode mode);
  void draw_option(QPainter& painter, const QRect& bounds,
                   const QString& label, bool active) const;
  void choose(core::CanvasWidgetMode mode);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  int box_end_{};
  std::array<int, 8> painted_{-1};  // what the last sync() repainted
  QToolButton* chevron_{};
  QMenu* menu_{};
  QAction* shape_{};
  QAction* transform_{};
  bool box_applicable_{true};
  bool handles_applicable_{true};
  bool editing_active_{true};
  bool mask_selection_{};
  bool transform_only_{};
  [[nodiscard]] bool second_active() const;
};

}  // namespace vecto::ui::windows
