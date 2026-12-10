#pragma once
// Lens Calibration's map (TRACK-004 T4b): the calibration clip's frame with the coverage grid (how many
// target points of the calibration frames fell in each cell), the calibration points and the held-out
// points, or, after a calibration, the residual map (mean reprojection error per cell, with each
// observation's error vector magnified). A selected frame's points are highlighted. The chrome follows
// the Interface theme; the data colours are fixed semantic colours readable on every theme. The data layer
// (cells, grid, points or residual vectors) is drawn once into a cached image, rebuilt when the scan, the
// result, the view, the size or the theme changes; a paint draws it and the highlighted frame on top
// (review m12: a 64 x 64 target over 60 frames is ~270k primitives).
#include "vecto/core/lens_calibration.hpp"
#include <QtGui/QImage>
#include <QtWidgets/QWidget>
#include <memory>
#include <optional>
#include <vector>

class QPainter;
namespace vecto::ui::windows {
class LensCalibrationMap final : public QWidget {
 public:
  enum class View { coverage, residuals };
  explicit LensCalibrationMap(QWidget* parent = nullptr);
  void set_scan(std::shared_ptr<const core::CalibrationScan>, std::vector<core::CalibrationFrameRole>);
  void set_result(std::shared_ptr<const core::CalibrationResult>);
  void set_view(View);
  void set_highlight(std::optional<std::size_t> detection);
  [[nodiscard]] View view() const noexcept { return view_; }
  [[nodiscard]] QString legend() const;
  QSize sizeHint() const override { return {300, 300}; }
 protected:
  void paintEvent(QPaintEvent*) override;
  void changeEvent(QEvent*) override;
 private:
  [[nodiscard]] QRectF frame_rect() const;
  void draw_layer(QPainter&) const;
  std::shared_ptr<const core::CalibrationScan> scan_;
  std::vector<core::CalibrationFrameRole> roles_;
  std::shared_ptr<const core::CalibrationResult> result_;
  core::CalibrationCoverage coverage_;
  std::vector<double> residual_cells_;
  View view_{View::coverage};
  std::optional<std::size_t> highlight_;
  QImage layer_;           // the data layer
  QRgb layer_theme_{};     // the theme it was drawn for (its background colour)
  bool layer_dirty_{true};
};
} // namespace vecto::ui::windows
