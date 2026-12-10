#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/brush_behavior.hpp"
#include "vecto/geometry/brush.hpp"
#include "brush_handwriting.hpp"
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QIcon>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QWidget>
#include <functional>
#include <vector>

namespace vecto::ui::windows {
core::CanonicalPath brush_sample_path();
core::EvaluatedAppearanceEntry preview_brush_entry(const core::AppearanceEntry& source);
// Draws evaluated brush marks: image tips through their frames (tips scaled to at
// most `tip_size` px), and Glaze rendering as each pixel's strongest mark.
void paint_brush_marks(QPainter& painter, const geometry::BrushCoverage& coverage, double base_opacity, int tip_size,
                       const std::function<QColor(const geometry::BrushMark&)>& color_of);
QPixmap brush_thumbnail(const core::AppearanceEntry& brush, QSize size, qreal dpr = 1, bool stroke_color = false, bool handwriting = false);
// The same thumbnail as an image: it touches no QPixmap, so it may render on worker threads.
QImage brush_thumbnail_image(const core::AppearanceEntry& brush, QSize size, qreal dpr = 1, bool stroke_color = false, bool handwriting = false);
QIcon brush_fitting_icon(core::BrushFitting fitting);
// Multiplies a painted preview by the brush texture mask (CPU reference), where
// `local_to_device` maps coverage coordinates to the image's device pixels.
QImage masked_brush_preview(QImage image, const geometry::BrushCoverage& coverage, const QTransform& local_to_device);
class BrushPreview final : public QWidget {
 public:
  std::function<void(int,double)> guidesEdited;
  std::function<void()> finished, canceled, selectionChanged;
  explicit BrushPreview(QWidget* parent = nullptr);
  void setBrush(const core::AppearanceEntry& entry);
  void setGuidesVisible(bool visible);
  void setStrokeColorVisible(bool visible);
  int selectedGuide() const;
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void keyPressEvent(QKeyEvent* event) override;
 private:
  void editGuide(double x);
  std::optional<core::AppearanceEntry> entry_;
  QPixmap cached_;
  QIcon cached_icon_;
  bool guides_{},stroke_color_{}; int guide_drag_{-1},selected_guide_{};
};

}  // namespace vecto::ui::windows
