#pragma once
#include "vecto/application/histogram.hpp"
#include <QPainter>
#include <QPainterPath>
#include <QWidget>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
enum class HistogramChannels { rgb, selected };
struct HistogramPresentation {
  application::HistogramSnapshot snapshot;
  HistogramChannels channels{HistogramChannels::rgb};
  unsigned selected{}; // 0 = Master/RGB, 1..3 = R/G/B.
  bool logarithmic{};
  std::optional<unsigned> color_component;
  double rotation{};
};
// Shared passive painter, independent of spline editing, focus and hit testing.
void paint_histogram(QPainter& painter, QRectF graph, const HistogramPresentation& view);
class HistogramView final : public QWidget {
 public:
  explicit HistogramView(QWidget* parent = nullptr);
  void setPresentation(HistogramPresentation presentation);
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  HistogramPresentation view_;
};
} // namespace vecto::ui::windows
