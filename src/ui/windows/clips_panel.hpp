#pragma once
#include "clips_animation_lanes.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "video_timing_controls.hpp"
#include "vecto/core/composition_time.hpp"
#include <optional>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QAbstractScrollArea>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QScrollBar>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
class ClipsCanvas final : public QAbstractScrollArea {
 public:
  ClipsCanvas(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
              std::function<void(QString)> error, QWidget* parent);
  ~ClipsCanvas() override;
  void refresh();
  void cancel(bool notify = true);
  // Called after a double-click opens a clip's source, so the Timeline can show its keys.
  std::function<void()> sourceOpened;
 protected:
  void mouseDoubleClickEvent(QMouseEvent* e) override;
  bool event(QEvent* e) override;
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent* e) override;
  void hideEvent(QHideEvent* e) override;
  void mousePressEvent(QMouseEvent* e) override;
  void mouseMoveEvent(QMouseEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
 private:
  void collect(const core::Uuid& id,std::vector<core::Uuid>& clips);
  core::VideoIntent timing(const core::Uuid& id) const;
  double position(double t) const;
  double seconds(double x) const;
  QRectF clip_rect(const core::Uuid& id,int row) const;
  double clip_length(const core::Uuid& id) const;
  void apply(QPointF pointer);
  [[nodiscard]] ClipsAnimationLanes::Geometry animation_geometry() const;
  bool press_animation_clip(QMouseEvent* e);
  struct Lane { std::string name; std::vector<core::Uuid> clips; };
  core::EditorServices& editor_; std::function<void()> changed_, preview_; std::function<void(QString)> error_;
  LatestPointerFrameCoalescer pointer_; core::Uuid board_; std::vector<Lane> lanes_;
  ClipsAnimationLanes animation_{editor_};
  double animation_press_frame_{};
  // The clip a Ctrl press on an edge toggles if it is released without dragging.
  std::optional<core::Uuid> ctrl_toggle_;
  std::vector<core::ClipTimingEdit> original_; std::vector<core::CompositionTimingEdit> compositions_; core::ClipEdit edit_{};
  QPointF press_; bool dragging_{}; double begin_{},end_{1},scale_{80},gesture_begin_{}; int gesture_scroll_{};
  static constexpr int label_width_=144,lane_height_=48,ruler_height_=26;
};
// Clips mode: the editorial timeline, or (Storyboard) the board's shots as cards.
class ClipsPanel final : public QWidget {
 public:
  ClipsPanel(core::EditorServices& editor,std::function<void()> changed,std::function<void()> preview,
             std::function<void(QString)> error,QWidget* parent=nullptr);
  void refresh();
  void cancel();
  void setSourceOpened(std::function<void()> opened) { canvas_->sourceOpened = std::move(opened); }
 private: core::EditorServices& editor_; ClipsCanvas* canvas_{}; VideoTimingControls* timing_{};
  QWidget* timeline_{};
};
} // namespace vecto::ui::windows
