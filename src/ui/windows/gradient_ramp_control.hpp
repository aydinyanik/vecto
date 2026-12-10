#pragma once

#include "color_picker_support.hpp"
#include "property_reset.hpp"
#include "control_default_values.hpp"
#include "vecto/core/material.hpp"
#include "vecto/core/gradient_color.hpp"

#include <QtWidgets/QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QToolButton>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDropEvent>
#include <QtCore/QEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPaintEvent>
#include <QtCore/QPointF>
#include <QtCore/QRectF>

class QComboBox;

namespace vecto::ui::windows {

class GradientRampControl final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(const core::Uuid&)> selected;
    std::function<void(double, core::Color)> inserted;
    std::function<bool()> begin_move;
    std::function<void(const core::Uuid&, double)> preview_move;
    std::function<void(const core::Uuid&)> removed;
    std::function<void()> finish_move;
    std::function<void()> cancel_move;
    std::function<bool(const std::vector<core::GradientStop>&)> changed;
    // Midpoint diamonds (drag inside begin_move/finish_move): the stop the section
    // arrives at and its new midpoint. Owners without it show no diamonds.
    std::function<void(const core::Uuid&, double)> preview_midpoint;
  };

  explicit GradientRampControl(Callbacks callbacks, QWidget* parent = nullptr,
                               std::vector<core::GradientStop> default_value = core::default_gradient_stops());

  void setDefaultValue(std::vector<core::GradientStop> value);
  void setMixedValue(bool mixed);
  const std::vector<core::GradientStop>& defaultValue() const noexcept;
  void editValue(const std::vector<core::GradientStop>& value);

  void setStops(std::vector<core::GradientStop> stops,
                std::optional<core::Uuid> selected = std::nullopt);
  // SWATCH-002: chain marks on stops linked to a color swatch, and swatch drags
  // (stop under the pointer, or empty) handled by the owner.
  void setSwatchHooks(std::function<bool(const core::Uuid&)> stop_linked,
                      std::function<bool(QDropEvent*, const core::Uuid&, bool drop)> swatch_drop);
  [[nodiscard]] const core::Uuid& selectedStop() const noexcept;
  [[nodiscard]] const std::vector<core::GradientStop>& stops() const noexcept { return stops_; }
  // Ramp position under a dropped color, and the same stop insertion a ramp click makes.
  [[nodiscard]] double dropOffset(QPointF position) const { return offset_for(position.x()); }
  void insertStop(double offset, core::Color color) {
    if (callbacks_.inserted) callbacks_.inserted(offset, color);
  }
  // CPANEL-004: the preview interpolates in the gradient's authored color space.
  void setInterpolation(core::BlendColorSpace space, bool longest_hue_route = false);

 protected:
  void paintEvent(QPaintEvent*) override;

  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  [[nodiscard]] QRectF ramp_rect() const;
  [[nodiscard]] double x_for(double offset) const;
  [[nodiscard]] double offset_for(double x) const;
  [[nodiscard]] const core::GradientStop* hit_stop(QPointF point) const;
  // The end stop of the section whose midpoint diamond is under `point`.
  [[nodiscard]] const core::GradientStop* hit_midpoint(QPointF point) const;
  // The diamond center of the section after stops_[index]; nullopt when hidden.
  [[nodiscard]] std::optional<QPointF> midpoint_center(std::size_t index) const;
  [[nodiscard]] core::Color sampled_color(double offset) const;
  void update_accessibility();
  void swatch_drag(QDropEvent* event, bool drop);

  Callbacks callbacks_;
  std::function<bool(const core::Uuid&)> stop_linked_;
  std::function<bool(QDropEvent*, const core::Uuid&, bool)> swatch_drop_;
  std::vector<core::GradientStop> stops_, default_value_;
  core::Uuid selected_, hovered_, hovered_midpoint_;
  QPointF drag_origin_;
  bool dragging_{}, remove_pending_{}, moved_{}, dragging_midpoint_{};
  core::BlendColorSpace interpolation_{core::BlendColorSpace::oklch};
  bool longest_hue_route_{};
};

// The shared stop shape editors: Interpolation (item data: GradientStopInterpolation)
// and Midpoint (5-95 %) of the section arriving at the selected stop. Show disables
// both without a section (the first stop) and Midpoint for a Sharp stop.
[[nodiscard]] QComboBox* gradient_stop_interpolation_combo(QWidget* parent);
[[nodiscard]] ui::ScrubbableDoubleSpinBox* gradient_stop_midpoint_field(QWidget* parent);
void show_gradient_stop_shape(QComboBox* interpolation, ui::ScrubbableDoubleSpinBox* midpoint,
                              const std::vector<core::GradientStop>& stops, const core::Uuid& selected,
                              bool mixed = false);
[[nodiscard]] core::GradientStopInterpolation gradient_stop_interpolation_at(const QComboBox* combo, int index);

// CPANEL-004 shared Interpolation selector (item data: BlendColorSpace).
[[nodiscard]] QComboBox* gradient_interpolation_combo(QWidget* parent);
[[nodiscard]] QToolButton* gradient_hue_route_button(QWidget* parent);
void show_gradient_hue_route(QToolButton* button, std::optional<bool> value);
// Index member spacing toggle: checked is Loop, unchecked Ends, empty mixed.
[[nodiscard]] QToolButton* gradient_index_spacing_button(QWidget* parent);
void show_gradient_index_spacing(QToolButton* button, std::optional<bool> loop);

}  // namespace vecto::ui::windows
