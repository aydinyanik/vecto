#pragma once
#include <QtWidgets/QWidget>
#include <functional>
#include <memory>

class QMenu;
namespace vecto::core { struct ActionResult; struct EditorServices; }
namespace vecto::ui::windows {
using ClipRangeCommand = std::function<void(const core::ActionResult&)>;
void append_clip_render_range_action(QMenu&, QWidget* owner, core::EditorServices&, ClipRangeCommand);

// Owned by the overview; the editor and frame-coordinate providers outlive this widget.
class TimelineClipRange final : public QWidget {
 public:
  TimelineClipRange(core::EditorServices&, ClipRangeCommand, std::function<double(double)> frame_x,
                    std::function<double(double)> frame_at, QWidget* parent);
  ~TimelineClipRange() override;
  bool refresh();
  QPointF handlePoint(bool end) const;
  void cancel();
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;
  void hideEvent(QHideEvent*) override;
  bool event(QEvent*) override;
 private:
  struct State;
  std::unique_ptr<State> state_;
  int hit(QPointF) const;
  void apply(QPointF);
};
} // namespace vecto::ui::windows
