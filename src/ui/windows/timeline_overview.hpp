#pragma once
#include "timeline_playhead_widgets.hpp"
#include "timeline_ruler_ticks.hpp"
#include "timeline_sound_beats.hpp"
#include "timeline_playback_cache.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "keyframe_marker.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "motion_profile_controls.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/motion_path_range.hpp"
#include <QtCore/QPointer>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <algorithm>
#include <cmath>
#include <functional>

namespace vecto::ui::windows {
class TimelineKeySelectionBar;
class TimelineClipRange;
class TimelineOverview final : public QWidget {
 public:
  using Command = std::function<void(const core::ActionResult&)>;
  TimelineOverview(core::EditorServices& editor, Command command, QWidget* parent = nullptr);
  std::function<void(std::int32_t)> scrubFrame;
  std::function<std::pair<std::uint64_t,std::uint64_t>()> particleReplay;
  void refresh(bool position_tangent_preview = false);
  double frameX(double frame) const;
  double frameAt(double x) const;
  QRectF playheadLabelRect() const;
  std::uint64_t keyBuildCount() const;
  std::size_t displayedKeyCount() const;
  std::optional<QPointF> selectionHandle(bool end) const;
  std::vector<MotionProfileControl> motionControls() const;
  void cancel();
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* e) override;
  void mouseMoveEvent(QMouseEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  bool event(QEvent* e) override;
  void hideEvent(QHideEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;
 private:
  struct Entry { core::TrackKeyRef ref; double frame; KeyframeMarker marker; QColor color;
    friend bool operator==(const Entry&, const Entry&) = default; };
  bool refresh_key_markers();
  enum class Gesture { none, scrub, marquee, move, scale_left, scale_right };
  std::optional<double> hit(double x) const;
  std::optional<std::size_t> motionHit(const std::vector<MotionProfileControl>&, QPointF) const;
  void sync_region();
  void update_selection_bar();
  void scrub(QPointF point);
  TimelinePlaybackCoverage cache_coverage_;
  core::EditorServices& editor_; Command command_;
  LatestPointerFrameCoalescer scrub_updates_;
  MotionProfileGesture motion_gesture_;
  TimelineKeySelectionBar* selection_bar_{};
  TimelineClipRange* clip_range_{};
  bool range_selected_here_{}, before_range_selected_here_{};
  std::vector<MotionProfileControl> motion_controls_;
  Qt::KeyboardModifiers scrub_modifiers_{};
  std::vector<Entry> entries_; std::vector<core::TrackKeyRef> selection_, before_selection_;
  std::vector<core::Uuid> owners_; core::Uuid artboard_;
  std::uint64_t revision_{~std::uint64_t{}}, builds_{};
  core::TimelineIntent preview_;
  QPixmap layer_, ruler_; bool dirty_{true}, ruler_dirty_{true};
  QRect playhead_damage_;
  KeyframeMarkerSprites marker_sprites_;
  Gesture gesture_{Gesture::none}; QPointF origin_;
  std::optional<std::pair<double,double>> region_, before_region_, drag_region_;
  std::optional<core::MotionPathRange> before_display_range_;
  std::optional<core::MotionPathRange> display_range_;
  int before_frame_{}; bool moved_{}, editing_{}, selection_only_{};
};
} // namespace vecto::ui::windows
