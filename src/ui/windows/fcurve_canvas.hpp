#pragma once

#include "vecto/core/editor_types.hpp"
#include "timeline_playhead_widgets.hpp"
#include "timeline_ruler_ticks.hpp"
#include "keyframe_marker.hpp"
#include "motion_bake_dialog.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "ui_theme_colors.hpp"

#include <QtCore/QPointer>
#include <QtCore/QScopedValueRollback>

#include <QtGui/QKeyEvent>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPainterPathStroker>
#include <QtGui/QWheelEvent>
#include <QtGui/QTransform>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <set>

namespace vecto::ui::windows {

class FCurveCanvas final : public QWidget {
 public:
  using Command = std::function<void(const core::ActionResult&)>;
  FCurveCanvas(core::EditorServices& editor, Command command, QWidget* parent = nullptr);

  void refresh(bool model_changed);

  [[nodiscard]] std::uint64_t pathBuildCount() const noexcept;
  [[nodiscard]] bool streamingPositionTangents() const noexcept;
  [[nodiscard]] QRectF plotRect() const;
  [[nodiscard]] QPointF graphPoint(double frame, double value) const;
  [[nodiscard]] QPointF graphValue(QPointF point) const;
  [[nodiscard]] std::optional<QPointF> keyPoint(core::TrackKeyRef ref) const;
  [[nodiscard]] std::optional<QPointF> tangentPoint(core::TrackKeyRef ref,
                                                   bool incoming) const;

  [[nodiscard]] QRectF playheadLabelRect() const;

  [[nodiscard]] bool speedVisible() const noexcept;
  [[nodiscard]] std::uint64_t speedBuildCount() const noexcept;
  [[nodiscard]] double speedMaximum() const noexcept;
  void setSpeedVisible(bool visible);

  static QColor propertyColor(std::string_view property);

  std::function<void()> toggleMode;
  std::function<void(std::int32_t)> scrubFrame;
  void frameAll();
  void frameSelection();
  void zeroTangentAngle();
  void zeroTangentLength();
  void cancelGesture();
  bool handle_tool_shortcut(QKeyEvent* event);

 protected:
  bool event(QEvent* event) override;
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent* event) override;
  void hideEvent(QHideEvent* event) override;

#include "fcurve_canvas_interaction.inc"
#include "fcurve_canvas_commands.inc"
#include "fcurve_speed_overlay.inc"

 private:
  void paint_curves(QPainter& p);
  struct Curve {
    core::AnimationTrack track;
    QPainterPath path;
    QColor color;
    mutable std::optional<QPainterPath> hit_path;
    QPainterPath speed_path;
    QPainterPath visible_path;  // `path` without segments wholly outside the widget.
  };
  bool selected(core::TrackKeyRef ref) const;
  static bool tangent_visible(const core::AnimationTrack& t, std::size_t i, bool incoming);
  QPointF tangent_point(const core::AnimationTrack& t, std::size_t i, bool incoming) const;
  QPointF handle_point(const core::AnimationTrack& t, std::size_t i, bool incoming) const;
#include "fcurve_track_extrapolation.inc"
  void rebuild_paths(bool expand_values = false);

#include "fcurve_canvas_framing.inc"

  void frame_keys(bool selection_only);
  void draw_grid(QPainter& p, QRectF r) const;

#include "fcurve_procedural_controls.inc"
#include "fcurve_motion_menu.inc"

  core::EditorServices& editor_;
  Command command_;
  LatestPointerFrameCoalescer pointer_updates_;
  Qt::KeyboardModifiers pointer_modifiers_{};
  bool pointer_moved_{};
  std::vector<Curve> curves_;
  double frame_min_{0}, frame_span_{300}, value_min_{-10}, value_span_{120};
  double drag_value_min_{}, drag_value_span_{120};
  double pan_frame_{}, pan_value_{};
  QPointF origin_, last_, key_origin_, tangent_vector_;
  double tangent_span_{}, tangent_slope_{};
  double pan_frame_span_{}, pan_value_span_{};
  int navigation_key_{};
  int move_shortcut_key_{};
  bool move_shortcut_held_{}, move_shortcut_used_{}, move_mode_{};
  bool zooming_{}, toggle_click_{}, tangent_chord_{};
  // The zoom drag (held NavigateKeyOrbit) scales only the time axis.
  bool zoom_time_only_{};
  core::TrackKeyRef drag_key_;
  bool framed_{}, editing_{}, pending_key_{}, tangent_{}, incoming_{}, duplicate_{};
  bool position_tangent_selection_{}, streaming_position_tangents_{};
  bool panning_{}, scrubbing_{}, marquee_{}, additive_{};
  double scrub_offset_{};
  std::int32_t scrub_start_frame_{};
  core::AnimationTangentMode tangent_mode_{core::AnimationTangentMode::unified};
  std::uint64_t path_builds_{};
  QPixmap layer_;
  bool layer_dirty_{true};
  bool speed_visible_{};
  double speed_maximum_{};
  std::uint64_t speed_builds_{};
};

}  // namespace vecto::ui::windows
