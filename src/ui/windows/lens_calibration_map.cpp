#include "lens_calibration_map.hpp"
#include "ui_theme_colors.hpp"
#include <QtCore/QEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
// Semantic data colours (not interface chrome): the same in every theme, outlined where they must read
// on light and dark surfaces alike.
const QColor kCoverage(56, 160, 220), kCalibration(70, 190, 110), kHeldOut(245, 145, 35), kHighlight(255, 214, 0), kVector(225, 60, 60);
QColor heat(double error) {
  // 0 px green -> 0.25 px yellow -> 0.5 px and above red.
  const double t = std::clamp(error / .5, 0., 1.);
  const QColor a = t < .5 ? QColor(70, 190, 110) : QColor(240, 200, 40), b = t < .5 ? QColor(240, 200, 40) : QColor(225, 60, 60);
  const double u = t < .5 ? t * 2 : t * 2 - 1;
  return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * u), float(a.greenF() + (b.greenF() - a.greenF()) * u),
                          float(a.blueF() + (b.blueF() - a.blueF()) * u), .78f);
}
} // namespace

LensCalibrationMap::LensCalibrationMap(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("tracking.calibration.map"));
  setFixedSize(300, 300);
  setAttribute(Qt::WA_OpaquePaintEvent);
}
void LensCalibrationMap::set_scan(std::shared_ptr<const core::CalibrationScan> scan, std::vector<core::CalibrationFrameRole> roles) {
  scan_ = std::move(scan);
  roles_ = std::move(roles);
  coverage_ = scan_ ? core::calibration_coverage(*scan_, roles_) : core::CalibrationCoverage{};
  layer_dirty_ = true;
  update();
}
void LensCalibrationMap::set_result(std::shared_ptr<const core::CalibrationResult> result) {
  result_ = std::move(result);
  residual_cells_.clear();
  if (result_ && scan_)
    residual_cells_ = core::calibration_residual_map(*result_, coverage_.columns, coverage_.rows, scan_->width, scan_->height);
  layer_dirty_ = true;
  update();
}
void LensCalibrationMap::set_view(View view) { view_ = view; layer_dirty_ = true; update(); }
void LensCalibrationMap::set_highlight(std::optional<std::size_t> detection) { highlight_ = detection; update(); }
QString LensCalibrationMap::legend() const {
  if (!scan_ || !scan_->width) return QStringLiteral("Detect the target to see its coverage");
  if (view_ == View::residuals) {
    if (!result_ || result_->residuals.empty()) return QStringLiteral("Calibrate to see the residuals");
    return QStringLiteral("Residuals · green 0, red ≥ 0.5 px · lines ×200");
  }
  return QStringLiteral("Coverage %1 % · reach %2 % to the corners").arg(std::lround(100 * coverage_.covered()))
      .arg(std::lround(100 * coverage_.reach));
}
QRectF LensCalibrationMap::frame_rect() const {
  const QRectF area(8, 8, width() - 16., height() - 34.);
  if (!scan_ || !scan_->width || !scan_->height) return area;
  const double aspect = double(scan_->width) / scan_->height;
  QSizeF size = area.width() / area.height() > aspect ? QSizeF(area.height() * aspect, area.height()) : QSizeF(area.width(), area.width() / aspect);
  return QRectF(area.center().x() - size.width() / 2, area.center().y() - size.height() / 2, size.width(), size.height());
}
void LensCalibrationMap::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) { layer_dirty_ = true; update(); }
}
void LensCalibrationMap::paintEvent(QPaintEvent*) {
  const auto background = theme_color(QColor(0x1d, 0x1d, 0x1d)).rgba();
  const qreal ratio = devicePixelRatioF();
  const QSize pixels(int(std::ceil(width() * ratio)), int(std::ceil(height() * ratio)));
  if (layer_dirty_ || layer_.size() != pixels || layer_theme_ != background) {
    layer_ = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
    layer_.setDevicePixelRatio(ratio);
    QPainter layer(&layer_);
    draw_layer(layer);
    layer_theme_ = background; layer_dirty_ = false;
  }
  QPainter p(this);
  p.drawImage(QPointF(0, 0), layer_);
  p.setRenderHint(QPainter::Antialiasing);
  if (scan_ && scan_->width && scan_->height && highlight_ && *highlight_ < scan_->detections.size()) {
    const auto frame = frame_rect();
    const double sx = frame.width() / scan_->width, sy = frame.height() / scan_->height;
    p.setPen(QPen(QColor(0, 0, 0, 170), 1));
    p.setBrush(kHighlight);
    for (const auto& q : scan_->detections[*highlight_].points) p.drawEllipse(QPointF(frame.left() + q.x * sx, frame.top() + q.y * sy), 2.6, 2.6);
  }
  p.setPen(theme_color(QColor(0xc8, 0xc8, 0xc8)));
  p.drawText(QRectF(4, height() - 24, width() - 8, 20), Qt::AlignCenter | Qt::TextSingleLine,
             p.fontMetrics().elidedText(legend(), Qt::ElideRight, width() - 8));
}
void LensCalibrationMap::draw_layer(QPainter& p) const {
  p.setRenderHint(QPainter::Antialiasing);
  p.fillRect(rect(), theme_color(QColor(0x1d, 0x1d, 0x1d)));
  const auto frame = frame_rect();
  p.fillRect(frame, theme_color(QColor(0x2a, 0x2a, 0x2a)));
  const auto text = theme_color(QColor(0xc8, 0xc8, 0xc8));
  if (scan_ && scan_->width && scan_->height) {
    const double sx = frame.width() / scan_->width, sy = frame.height() / scan_->height;
    const auto at = [&](core::Point q) { return QPointF(frame.left() + q.x * sx, frame.top() + q.y * sy); };
    const double cell_w = frame.width() / coverage_.columns, cell_h = frame.height() / coverage_.rows;
    for (std::uint32_t y = 0; y < coverage_.rows; ++y)
      for (std::uint32_t x = 0; x < coverage_.columns; ++x) {
        const QRectF cell(frame.left() + x * cell_w, frame.top() + y * cell_h, cell_w, cell_h);
        const auto index = std::size_t(y) * coverage_.columns + x;
        if (view_ == View::residuals) {
          if (index < residual_cells_.size() && residual_cells_[index] >= 0) p.fillRect(cell.adjusted(.5, .5, -.5, -.5), heat(residual_cells_[index]));
        } else if (const auto count = coverage_.cells[index]) {
          auto c = kCoverage;
          c.setAlphaF(float(.18 + .55 * std::min(1., count / 40.)));
          p.fillRect(cell.adjusted(.5, .5, -.5, -.5), c);
        }
      }
    // Grid lines and the frame border (chrome).
    auto grid = text; grid.setAlphaF(.12f);
    p.setPen(QPen(grid, 1));
    for (std::uint32_t x = 1; x < coverage_.columns; ++x) p.drawLine(QPointF(frame.left() + x * cell_w, frame.top()), QPointF(frame.left() + x * cell_w, frame.bottom()));
    for (std::uint32_t y = 1; y < coverage_.rows; ++y) p.drawLine(QPointF(frame.left(), frame.top() + y * cell_h), QPointF(frame.right(), frame.top() + y * cell_h));
    if (view_ == View::coverage) {
      p.setPen(Qt::NoPen);
      for (std::size_t i = 0; i < scan_->detections.size() && i < roles_.size(); ++i) {
        if (roles_[i] == core::CalibrationFrameRole::unused) continue;
        const bool held = roles_[i] == core::CalibrationFrameRole::held_out;
        if (held) { p.setBrush(Qt::NoBrush); p.setPen(QPen(kHeldOut, 1.2)); } else { p.setPen(Qt::NoPen); p.setBrush(kCalibration); }
        for (const auto& q : scan_->detections[i].points) p.drawEllipse(at(q), held ? 2. : 1.4, held ? 2. : 1.4);
      }
    } else if (result_) {
      constexpr double kMagnify = 200;
      for (const auto& r : result_->residuals) {
        if (r.held_out) continue;
        // Observations left out of the final fit (outliers) in the held-out colour.
        p.setPen(QPen(r.outlier ? kHeldOut : kVector, 1));
        const auto a = at(r.position);
        p.drawLine(a, a + QPointF(r.error.x * kMagnify * sx, r.error.y * kMagnify * sy));
      }
    }
  }
  p.setBrush(Qt::NoBrush);
  auto border = text; border.setAlphaF(.55f);
  p.setPen(QPen(border, 1));
  p.drawRect(frame.adjusted(-.5, -.5, .5, .5));
}
} // namespace vecto::ui::windows
