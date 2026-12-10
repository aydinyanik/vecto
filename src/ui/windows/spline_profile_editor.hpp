#pragma once
#include "curve_tangent_controls.hpp"
#include "histogram_view.hpp"

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "control_default_values.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "../field_menu_command.hpp"

#include <QtCore/QDynamicPropertyChangeEvent>
#include <QtCore/QPointF>
#include <QtCore/QPointer>
#include <QtGui/QAccessible>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QFontMetrics>
#include <QtGui/QHideEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QLinearGradient>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

// Direct-manipulation editor for authoritative spline-profile intent. The curve
// is transient UI: drag previews stream through one Editor transaction.
class SplineProfileEditor final : public QWidget {
 public:
  enum class Owner { effector, field, effect, noise, deformer };
  using ApplyCallback = std::function<core::ActionResult(
      const std::vector<core::SplineProfilePoint>&, bool streaming)>;
  struct GestureCallbacks {
    std::function<bool()> begin;
    std::function<void()> finish,cancel;
  };
  void setGestureCallbacks(GestureCallbacks callbacks);
  void setProfile(const std::vector<core::SplineProfilePoint>& profile);

  // Presentation only: reference profiles never participate in hit testing,
  // selection, resets or document edits.
  struct ReferenceCurve {
    std::vector<core::SplineProfilePoint> points;
    QPen pen;
  };
  void setCurvePresentation(QPen active_pen, std::vector<ReferenceCurve> references,
                            bool identity_diagonal = false, bool tonal_axes = false);

  SplineProfileEditor(core::EditorServices& editor, Owner owner, core::Uuid target,
                      std::string profile_key,
                      std::vector<core::SplineProfilePoint> profile,
                      double minimum_value, double maximum_value,
                      std::vector<core::Uuid> selection,
                      std::function<void(std::vector<core::Uuid>)> selection_changed,
                      std::function<void()> committed,
                      std::function<void()> preview,
                      std::function<void(QString)> failed,
                      QWidget* parent = nullptr,
                      ApplyCallback apply_callback = {},
                      std::optional<std::vector<core::SplineProfilePoint>> default_value = std::nullopt);

  void setDefaultValue(std::vector<core::SplineProfilePoint> value);
  const std::vector<core::SplineProfilePoint>& defaultValue() const noexcept;
  void setWholeProfileApplyCallback(ApplyCallback callback);
  // Hierarchy Noise remaps bound absolute controls to the graph, allowing crossed handles.
  void setAdjacentHandleBounds(bool enabled);
  void setRangePresentation(bool circular, double rotation, QString input, QString output, double hue_offset = 0);
  void setSampleMarker(std::optional<double> input);
  // Shared authored interior ordinals remain editable; unmatched points remain
  // selectable for inspection. Point creation/removal needs matching topology.
  void setCorrespondingPointCount(std::size_t count, bool mixed);
  void editValue(std::vector<core::SplineProfilePoint> value, bool preserve_ids = false);
  void selectPoint(core::Uuid point);
  void restoreSelectedPoints(std::vector<core::Uuid> points);
  // Numeric companions use this same profile mutation path. The host owns the
  // scrub transaction; this method neither commits nor rebuilds its source UI.
  bool editSelectedPointCoordinate(bool input, double coordinate);

  bool cancelGesture();

  [[nodiscard]] bool gestureActive() const noexcept;

  [[nodiscard]] const std::vector<core::Uuid>& selected_point_ids() const noexcept;
  [[nodiscard]] const std::vector<core::SplineProfilePoint>& profile() const noexcept;

  [[nodiscard]] QRectF plotRect() const;
  [[nodiscard]] bool tangentGestureAt(QPointF position) const;

  void setHistogram(HistogramPresentation presentation);
  protected:
  bool event(QEvent* event) override;

  void paintEvent(QPaintEvent*) override;

  void mousePressEvent(QMouseEvent* event) override;

  void contextMenuEvent(QContextMenuEvent* event) override;

  void mouseMoveEvent(QMouseEvent* event) override;

  void mouseReleaseEvent(QMouseEvent* event) override;

  void hideEvent(QHideEvent* event) override;

  void mouseDoubleClickEvent(QMouseEvent* event) override;

  void keyPressEvent(QKeyEvent* event) override;

  private:
   HistogramPresentation histogram_;
  enum class Part { anchor, incoming, outgoing };
  struct Hit final { std::size_t index{}; Part part{}; };
  bool point_editable(std::size_t index) const;

  void apply_pointer(QPointF position);

  bool is_selected(const core::Uuid& id) const;
  void refresh_accessible_point();
  void notify_selection();
  void select_anchor(std::size_t index, bool additive, bool toggle);
  void apply_handle_command(bool zero_length);
  void apply_tangent_mode(ProfileTangentCommand command);
  void remove_selected_points();
  void show_point_menu(QPoint global_position);

  QPainterPath curve_path(const std::vector<core::SplineProfilePoint>& points) const;

  QRectF graph_rect() const;
  QPointF view(double position, double value) const;
  core::Point value(QPointF point) const;
  std::optional<Hit> hit_test(QPointF position) const;
  void clamp_handles(std::vector<core::SplineProfilePoint>& profile,
                     std::size_t index) const;
  bool apply(std::vector<core::SplineProfilePoint>& profile, bool streaming, bool whole = false);

  core::EditorServices& editor_;
  Owner owner_;
  core::Uuid target_;
  std::string profile_key_;
  std::vector<core::SplineProfilePoint> profile_, before_;
  QPen active_pen_{QColor(QStringLiteral("#D48643")), 2};
  std::vector<ReferenceCurve> reference_curves_;
  bool identity_diagonal_{};
  bool range_axes_{}, circular_{};
  double axis_rotation_{}, hue_offset_{};
  QString input_label_{"Input"}, output_label_{"Output"};
  std::optional<double> sample_marker_;
  bool tonal_axes_{};
  bool adjacent_handles_{true};
  bool mixed_topology_{};
  std::size_t corresponding_count_{};
  QString accessible_point_text_;
  std::vector<core::Uuid> selected_ids_;
  double minimum_value_{};
  double maximum_value_{1.0};
  std::function<void(std::vector<core::Uuid>)> selection_changed_;
  std::function<void()> committed_, preview_;
  std::vector<core::SplineProfilePoint> default_value_;
  bool before_mixed_{};
  std::function<void(QString)> failed_;
  ApplyCallback apply_callback_;
  ApplyCallback whole_profile_apply_;
  GestureCallbacks gestures_;
  LatestPointerFrameCoalescer pointer_updates_;
  QPointF press_position_;
  Qt::KeyboardModifiers pointer_modifiers_{};
  bool pointer_moved_{};
  std::size_t selected_{};
  Part active_part_{Part::anchor};
  bool dragging_{};
};

}  // namespace vecto::ui::windows
