#include "color_field_picker.hpp"

#include "color_picker_support.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/application/color_picker.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

using application::ColorWheelKind;
constexpr int kFieldColumns = 96, kFieldRows = 64;
// Hue round trips jitter; smaller hue changes reuse the cached field.
constexpr double kFieldHueTolerance = .2;

bool hue_changed(double a, double b) {
  return std::abs(std::fmod(a - b + 540.0, 360.0) - 180.0) > kFieldHueTolerance;
}

void marker(QPainter& painter, QPointF at, QColor fill, double radius, bool strong) {
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(QColor(0, 0, 0, 170), strong ? 3.5 : 2.5));
  painter.drawEllipse(at, radius, radius);
  painter.setPen(QPen(strong ? Qt::white : QColor(0xDD, 0xDD, 0xDD), strong ? 2 : 1.5));
  painter.setBrush(fill);
  painter.drawEllipse(at, radius, radius);
}

}  // namespace

ColorFieldPicker::ColorFieldPicker(Callbacks callbacks, QWidget* parent)
  : QWidget(parent), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("ColorFieldPicker"));
  setFocusPolicy(Qt::StrongFocus);
  setFixedHeight(kHeight);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setAccessibleName(QStringLiteral("Color picker"));
  setAccessibleDescription(QStringLiteral(
      "Drag the field for saturation and brightness, the strip for hue and the lower strip for opacity. "
      "Arrow keys nudge (Alt: hue, Shift: ×10); Escape cancels a drag."));
  at_ = coordinates(color_);
}

void ColorFieldPicker::setWheel(ColorWheelKind wheel) {
  if (wheel_ == wheel) return;
  wheel_ = wheel;
  at_ = coordinates(color_);
  field_image_ = hue_image_ = {};
  update();
}

void ColorFieldPicker::setGamut(core::ColorProfile gamut) {
  if (gamut_ == gamut) return;
  gamut_ = gamut;
  at_ = coordinates(color_);
  field_image_ = hue_image_ = {};
  update();
}

void ColorFieldPicker::setPrintGamut(PrintTest printable) {
  print_test_ = std::move(printable);
  field_image_ = {};
  update();
}

void ColorFieldPicker::setColor(core::Color color) {
  if (drag_ != Drag::none || color == color_) return;  // The gesture owns the displayed value.
  color_ = color;
  const auto next = coordinates(color);
  // Neutral colors have no hue: keep the last hue so the field does not jump.
  at_ = {next.s < 1e-3 ? at_.hue : next.hue, next.s, next.v, next.alpha};
  update();
}

void ColorFieldPicker::setMixed(bool mixed) {
  if (mixed_ != mixed) { mixed_ = mixed; update(); }
}

void ColorFieldPicker::setHarmony(std::vector<HarmonyMarker> markers) {
  harmony_ = std::move(markers);
  update();
}

void ColorFieldPicker::setFieldMarkers(std::vector<core::Color> colors, int active) {
  if (colors == field_markers_ && active == active_field_marker_) return;
  field_markers_ = std::move(colors);
  active_field_marker_ = active;
  update();
}

ColorFieldPicker::Coordinates ColorFieldPicker::coordinates(core::Color color) const {
  if (wheel_ == ColorWheelKind::oklch) {
    const auto sv = application::okhsv_coordinates(color, gamut_);
    return {core::animation_oklch(color).hue, sv[0], sv[1], color.alpha};
  }
  const auto hsv = application::color_channels(color, application::ColorModel::hsv, gamut_);
  const double hue = wheel_ == ColorWheelKind::ryb ? application::ryb_hue_from_hsv_hue(hsv.values[0])
                                                   : core::wrap_color_hue(hsv.values[0]);
  return {hue, std::clamp(hsv.values[1] / 100.0, 0.0, 1.0), std::clamp(hsv.values[2] / 100.0, 0.0, 1.0),
          color.alpha};
}

core::Color ColorFieldPicker::colorAt(const Coordinates& at) const {
  if (wheel_ == ColorWheelKind::oklch) return application::okhsv_color(at.hue, at.s, at.v, at.alpha, gamut_);
  const double hue = wheel_ == ColorWheelKind::ryb ? application::hsv_hue_from_ryb_hue(at.hue) : at.hue;
  auto color = application::color_from_channels({{hue, at.s * 100.0, at.v * 100.0}, at.alpha},
                                                application::ColorModel::hsv, gamut_);
  color.alpha = at.alpha;
  return color;
}

core::Color ColorFieldPicker::hueColor(double hue) const { return colorAt({hue, 1, 1, 1}); }

QRectF ColorFieldPicker::fieldRect() const { return {0, 0, static_cast<double>(width()), static_cast<double>(kFieldHeight)}; }
QRectF ColorFieldPicker::hueRect() const {
  return {0, kFieldHeight + kGap + 0.0, static_cast<double>(width()), static_cast<double>(kHueHeight)};
}
QRectF ColorFieldPicker::alphaRect() const {
  return {0, hueRect().bottom() + kGap, static_cast<double>(width()), static_cast<double>(kAlphaHeight)};
}

QPointF ColorFieldPicker::fieldPoint(core::Color color) const {
  const auto at = coordinates(color);
  const auto rect = fieldRect();
  return {rect.left() + at.s * rect.width(), rect.top() + (1 - at.v) * rect.height()};
}

QPointF ColorFieldPicker::huePoint(double hue) const {
  const auto rect = hueRect();
  return {rect.left() + core::wrap_color_hue(hue) / 360.0 * rect.width(), rect.center().y()};
}

void ColorFieldPicker::rebuildField() {
  // The perceptual field is bilinear per hue; one cusp search serves every pixel.
  const auto cusp = application::gamut_cusp(at_.hue, gamut_);
  std::vector<core::Color> colors;
  colors.reserve(kFieldColumns * kFieldRows);
  for (int row = 0; row < kFieldRows; ++row)
    for (int column = 0; column < kFieldColumns; ++column) {
      const double s = (column + .5) / kFieldColumns, v = 1 - (row + .5) / kFieldRows;
      if (wheel_ == ColorWheelKind::oklch)
        colors.push_back(core::animation_rgb({v * (1 - s + s * cusp.lightness), v * s * cusp.chroma, at_.hue, 1}));
      else
        colors.push_back(colorAt({at_.hue, s, v, 1}));
    }
  std::vector<char> printable;
  if (print_test_) printable = print_test_(colors);
  QImage image(kFieldColumns, kFieldRows, QImage::Format_ARGB32);
  for (int row = 0; row < kFieldRows; ++row) {
    auto* line = reinterpret_cast<QRgb*>(image.scanLine(row));
    for (int column = 0; column < kFieldColumns; ++column) {
      const auto index = static_cast<std::size_t>(row * kFieldColumns + column);
      QColor color = qt_color(colors[index]);
      // Outside the press gamut: a light diagonal hatch over the true color.
      if (!printable.empty() && !printable[index] && ((row + column) / 2) % 3 == 0) color = color.darker(160);
      line[column] = color.rgba();
    }
  }
  field_image_ = image;
  field_hue_ = at_.hue;
}

void ColorFieldPicker::rebuildHue() {
  QImage image(360, 1, QImage::Format_ARGB32);
  for (int x = 0; x < 360; ++x) image.setPixelColor(x, 0, qt_color(hueColor(x + .5)));
  hue_image_ = image;
}

void ColorFieldPicker::resizeEvent(QResizeEvent*) { update(); }

void ColorFieldPicker::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  if (field_image_.isNull() || hue_changed(field_hue_, at_.hue)) rebuildField();
  if (hue_image_.isNull()) rebuildHue();
  const auto field = fieldRect();
  painter.drawImage(field, field_image_);

  const auto hue = hueRect();
  QPainterPath hue_clip;
  const qreal hue_radius = ui_corner_radius(hue.height() / 2, this);
  hue_clip.addRoundedRect(hue, hue_radius, hue_radius);
  painter.save();
  painter.setClipPath(hue_clip);
  painter.drawImage(hue, hue_image_);
  painter.restore();

  const auto alpha = alphaRect();
  QPainterPath alpha_clip;
  const qreal alpha_radius = ui_corner_radius(alpha.height() / 2, this);
  alpha_clip.addRoundedRect(alpha, alpha_radius, alpha_radius);
  paint_checkerboard(painter, alpha_clip, alpha.toAlignedRect(), 6);
  QLinearGradient ramp(alpha.topLeft(), alpha.topRight());
  auto opaque = color_;
  opaque.alpha = 1;
  QColor end = qt_color(opaque), start = end;
  start.setAlpha(0);
  ramp.setColorAt(0, start);
  ramp.setColorAt(1, end);
  painter.fillPath(alpha_clip, ramp);

  // Gradient keys / recolor sources, joined in order.
  if (!field_markers_.empty()) {
    painter.setPen(QPen(QColor(255, 255, 255, 120), 1, Qt::DashLine));
    for (std::size_t i = 1; i < field_markers_.size(); ++i)
      painter.drawLine(fieldPoint(field_markers_[i - 1]), fieldPoint(field_markers_[i]));
    for (std::size_t i = 0; i < field_markers_.size(); ++i) {
      const bool active = static_cast<int>(i) == active_field_marker_;
      marker(painter, fieldPoint(field_markers_[i]), qt_color(field_markers_[i]), active ? 6 : 4, active);
    }
  }
  if (!mixed_) {
    marker(painter, {field.left() + at_.s * field.width(), field.top() + (1 - at_.v) * field.height()},
           qt_color(color_), 7, true);
    marker(painter, {alpha.left() + at_.alpha * alpha.width(), alpha.center().y()}, qt_color(color_), 6, false);
  }
  if (harmony_.size() > 1) {
    for (std::size_t i = harmony_.size(); i-- > 0;)
      marker(painter, huePoint(harmony_[i].hue), qt_color(harmony_[i].color), i == 0 ? 7 : 5.5, i == 0);
  } else {
    marker(painter, huePoint(at_.hue), qt_color(hueColor(at_.hue)), 7, true);
  }
}

void ColorFieldPicker::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) { QWidget::mousePressEvent(event); return; }
  const auto point = event->position();
  Drag kind = Drag::none;
  harmony_drag_ = -1;
  for (std::size_t i = 1; i < harmony_.size(); ++i) {
    const auto at = huePoint(harmony_[i].hue);
    if (harmony_[i].draggable && std::hypot(point.x() - at.x(), point.y() - at.y()) <= 8) {
      kind = Drag::harmony;
      harmony_drag_ = static_cast<int>(i);
      break;
    }
  }
  if (kind == Drag::none) {
    if (fieldRect().adjusted(-4, -4, 4, 4).contains(point)) kind = Drag::field;
    else if (hueRect().adjusted(-4, -4, 4, 4).contains(point)) kind = Drag::hue;
    else if (alphaRect().adjusted(-4, -4, 4, 4).contains(point)) kind = Drag::alpha;
  }
  if (kind == Drag::none) return;
  setFocus(Qt::MouseFocusReason);
  if (kind == Drag::harmony) {
    drag_ = kind;
    event->accept();
    return;
  }
  if (!callbacks_.begin || !callbacks_.begin()) return;
  drag_ = kind;
  press_at_ = at_;
  dragTo(point);
  event->accept();
}

void ColorFieldPicker::mouseMoveEvent(QMouseEvent* event) {
  if (drag_ != Drag::none) dragTo(event->position());
}

void ColorFieldPicker::mouseReleaseEvent(QMouseEvent* event) {
  if (drag_ == Drag::none || event->button() != Qt::LeftButton) return;
  dragTo(event->position());
  finishDrag(true);
}

void ColorFieldPicker::dragTo(QPointF point) {
  const auto unit = [](double value, double from, double size) { return std::clamp((value - from) / size, 0.0, 1.0); };
  if (drag_ == Drag::harmony) {
    const auto hue = hueRect();
    if (callbacks_.harmony_dragged)
      callbacks_.harmony_dragged(harmony_drag_, unit(point.x(), hue.left(), hue.width()) * 360.0);
    return;
  }
  auto at = at_;
  if (drag_ == Drag::field) {
    const auto field = fieldRect();
    at.s = unit(point.x(), field.left(), field.width());
    at.v = 1 - unit(point.y(), field.top(), field.height());
  } else if (drag_ == Drag::hue) {
    const auto hue = hueRect();
    at.hue = std::min(unit(point.x(), hue.left(), hue.width()) * 360.0, 359.999);
  } else {
    const auto alpha = alphaRect();
    at.alpha = unit(point.x(), alpha.left(), alpha.width());
  }
  emitPreview(at);
}

void ColorFieldPicker::emitPreview(const Coordinates& at) {
  at_ = at;
  color_ = colorAt(at);
  if (callbacks_.preview) callbacks_.preview(color_);
  update();
}

void ColorFieldPicker::finishDrag(bool commit) {
  const auto kind = drag_;
  drag_ = Drag::none;
  harmony_drag_ = -1;
  if (kind == Drag::harmony) return;
  if (commit) {
    if (callbacks_.commit) callbacks_.commit();
  } else {
    at_ = press_at_;
    if (callbacks_.cancel) callbacks_.cancel();
  }
  update();
}

void ColorFieldPicker::nudge(double hue, double s, double v) {
  if (!callbacks_.begin || !callbacks_.begin()) return;
  auto at = at_;
  at.hue = core::wrap_color_hue(at.hue + hue);
  at.s = std::clamp(at.s + s, 0.0, 1.0);
  at.v = std::clamp(at.v + v, 0.0, 1.0);
  emitPreview(at);
  if (callbacks_.commit) callbacks_.commit();
}

void ColorFieldPicker::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && drag_ != Drag::none) {
    finishDrag(false);
    event->accept();
    return;
  }
  if (drag_ != Drag::none) { event->accept(); return; }
  const double step = event->modifiers().testFlag(Qt::ShiftModifier) ? .1 : .01;
  const bool hue = event->modifiers().testFlag(Qt::AltModifier);
  switch (event->key()) {
    case Qt::Key_Left: hue ? nudge(-step * 100, 0, 0) : nudge(0, -step, 0); break;
    case Qt::Key_Right: hue ? nudge(step * 100, 0, 0) : nudge(0, step, 0); break;
    case Qt::Key_Up: nudge(0, 0, step); break;
    case Qt::Key_Down: nudge(0, 0, -step); break;
    default: QWidget::keyPressEvent(event); return;
  }
  event->accept();
}

}  // namespace vecto::ui::windows
