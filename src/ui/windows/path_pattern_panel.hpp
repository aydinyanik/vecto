#pragma once
#include "vecto/core/path_pattern_selection.hpp"
#include <QtCore/QPointer>
#include <QtWidgets/QFrame>
#include <functional>
class QComboBox;
class QCheckBox;
class QLabel;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
// Non-modal tool panel; selection preview is supplied to the canvas renderer, never painted here.
class PathPatternPanel final : public QFrame {
 public:
  struct Callbacks {
    std::function<void(const std::vector<core::PathComponentRef>&)> preview;
    std::function<void(bool, const std::vector<core::PathComponentRef>&)> finish;
    std::function<bool()> valid;
    std::function<void()> repaint_canvas;
  };
  PathPatternPanel(const core::PathIntent& path, std::vector<core::PathComponentRef> original,
      std::optional<core::Uuid> active, Callbacks callbacks, QWidget* canvas);
  void open_at_canvas();
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
  void moveEvent(QMoveEvent* event) override;
 private:
  void update_preview();
  void finish(bool apply);
  core::PathPatternSelection source_;
  std::vector<core::PathComponentRef> original_, preview_;
  std::optional<core::Uuid> active_;
  std::vector<std::size_t> closed_sizes_;
  Callbacks callbacks_;
  QPointer<QWidget> canvas_;
  QComboBox *mode_{}, *spacing_{}, *combine_{};
  ScrubbableDoubleSpinBox *take_{}, *skip_{}, *count_{}, *offset_{};
  QCheckBox *reverse_{}, *from_active_{}, *endpoints_{}, *restart_{};
  QLabel *summary_{}, *grip_{};
  bool finished_{}, dragging_{};
  QPoint drag_offset_;
};
} // namespace vecto::ui::windows
