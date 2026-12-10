#include "lens_designer_preview.hpp"
#include "ui_canvas_theme.hpp"
#include "ui_theme_colors.hpp"
#include <QtGui/QFontMetricsF>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <algorithm>
#include <cmath>
#include <functional>

namespace vecto::ui::windows {
namespace {
constexpr double kHandleRadius = 9.;

QColor canvas_color(const core::Color& color) {
  return QColor::fromRgbF(float(color.red), float(color.green), float(color.blue), float(color.alpha));
}
} // namespace

LensDesignerPreview::LensDesignerPreview(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("LensDesignerPreview"));
  setAccessibleName(QStringLiteral("Lens Designer preview"));
  setMouseTracking(true);
  setFocusPolicy(Qt::ClickFocus);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void LensDesignerPreview::setImage(QImage image, const View& view) {
  image_ = std::move(image);
  view_ = view;
  update();
}

void LensDesignerPreview::setView(const View& view) {
  view_ = view;
  update();
}

QSize LensDesignerPreview::sizeHint() const { return {480, 270}; }
QSize LensDesignerPreview::minimumSizeHint() const { return {240, 135}; }

QRectF LensDesignerPreview::frameRect() const {
  const QRectF area = QRectF(rect()).adjusted(6, 6, -6, -6);
  if (view_.frame.width <= 0 || view_.frame.height <= 0 || area.isEmpty()) return area;
  const double aspect = view_.frame.width / view_.frame.height;
  QSizeF size(area.width(), area.width() / aspect);
  if (size.height() > area.height()) size = {area.height() * aspect, area.height()};
  return {area.center().x() - size.width() / 2, area.center().y() - size.height() / 2, size.width(), size.height()};
}

QPointF LensDesignerPreview::toWidget(core::Point point) const {
  const auto box = frameRect();
  if (view_.frame.width <= 0 || view_.frame.height <= 0) return box.center();
  return {box.left() + (point.x - view_.frame.x) / view_.frame.width * box.width(),
          box.top() + (point.y - view_.frame.y) / view_.frame.height * box.height()};
}

core::Point LensDesignerPreview::toFrame(QPointF point) const {
  const auto box = frameRect();
  if (box.width() <= 0 || box.height() <= 0) return view_.light;
  return {view_.frame.x + (point.x() - box.left()) / box.width() * view_.frame.width,
          view_.frame.y + (point.y() - box.top()) / box.height() * view_.frame.height};
}

void LensDesignerPreview::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  // The preview sits on the canvas workspace tone of the active theme.
  const auto palette = canvas_theme_palette();
  painter.fillRect(rect(), canvas_color(palette.workspace[0]));
  const auto box = frameRect();
  if (!image_.isNull()) painter.drawImage(box, image_);
  if (view_.frame.width <= 0 || view_.frame.height <= 0) return;
  const QColor ink = canvas_color(palette.view_control_icon);
  const QColor puck = canvas_color(palette.view_control);
  const QColor accent = canvas_color(palette.view_control_engaged);
  // Lines drawn over the flare image follow the image's tone, not the interface's:
  // the light contrast stroke (as icons on the engaged accent keep it) over a dark
  // halo, so they read in every theme on the dark checker, black and bright frames.
  const QColor over = canvas_color(palette.view_control_engaged_icon);
  QColor halo = canvas_color(palette.tracking_backing);
  halo.setAlpha(120);
  const auto with_alpha = [](QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
  };
  const auto haloed = [&](QPen pen, const std::function<void()>& draw) {
    QPen back(halo, pen.widthF() + 2.);
    back.setCapStyle(Qt::RoundCap);
    painter.setPen(back);
    draw();
    painter.setPen(pen);
    draw();
  };
  painter.save();
  painter.setClipRect(box);

  if (view_.triggers) {
    // Center Distance: 0 at the Lens Center, 0.5 and 1 (a frame corner) as rings.
    const double half_diagonal = .5 * std::hypot(view_.frame.width, view_.frame.height);
    const double scale = box.width() / view_.frame.width;
    const auto center = toWidget(view_.center);
    painter.setBrush(Qt::NoBrush);
    for (const double fraction : {.5, 1.}) {
      const double radius = half_diagonal * fraction * scale;
      haloed(QPen(with_alpha(over, fraction < 1 ? 190 : 230), 1., Qt::DashLine),
             [&] { painter.drawEllipse(center, radius, radius); });
    }
    // Edge Trigger: 0 a quarter of the short side inside the frame, 0.5 on its edge.
    const double margin = .25 * std::min(view_.frame.width, view_.frame.height) * scale;
    QPen band(accent, 1.5, Qt::DashDotLine);
    painter.setPen(band);
    painter.drawRect(box.adjusted(margin, margin, -margin, -margin));
    painter.setPen(QPen(accent, 2.));
    painter.drawRect(box.adjusted(1, 1, -1, -1));
  }

  // The light–centre axis and the Lens Center.
  const auto light = toWidget(view_.light);
  const auto center = toWidget(view_.center);
  const QPointF direction = center - light;
  const double length = std::hypot(direction.x(), direction.y());
  if (length > 1e-6) {
    const QPointF unit = direction / length;
    const double reach = std::hypot(box.width(), box.height()) * 2;
    haloed(QPen(with_alpha(over, 210), 1., Qt::DashLine),
           [&] { painter.drawLine(light - unit * reach * .25, light + unit * reach); });
  }
  haloed(QPen(over, 1.5), [&] {
    painter.drawLine(center + QPointF(-6, 0), center + QPointF(6, 0));
    painter.drawLine(center + QPointF(0, -6), center + QPointF(0, 6));
  });
  painter.restore();

  // The preview light handle, labelled: it never changes the document.
  painter.setPen(QPen(puck, 4.));
  painter.setBrush(Qt::NoBrush);
  painter.drawEllipse(light, kHandleRadius, kHandleRadius);
  painter.setPen(QPen(view_.moved ? accent : ink, 2.));
  painter.drawEllipse(light, kHandleRadius, kHandleRadius);
  painter.setBrush(view_.moved ? accent : ink);
  painter.drawEllipse(light, 2.5, 2.5);
  const QString label = QStringLiteral("Preview light — not saved");
  const QFontMetricsF metrics(font());
  const QSizeF text_size(metrics.horizontalAdvance(label) + 12, metrics.height() + 6);
  QPointF corner = light + QPointF(kHandleRadius + 6, -text_size.height() / 2);
  if (corner.x() + text_size.width() > width() - 4) corner.setX(light.x() - kHandleRadius - 6 - text_size.width());
  corner.setY(std::clamp(corner.y(), 4., std::max(4., height() - text_size.height() - 4)));
  const QRectF tag(corner, text_size);
  painter.setPen(Qt::NoPen);
  painter.setBrush(puck);
  const qreal tag_radius = ui_corner_radius(4, this);
  painter.drawRoundedRect(tag, tag_radius, tag_radius);
  painter.setPen(ink);
  painter.drawText(tag, Qt::AlignCenter, label);
}

void LensDesignerPreview::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);
  const auto at = event->position();
  const auto light = toWidget(view_.light);
  // Grab the handle, or click anywhere in the frame to place the preview light there.
  if (std::hypot(at.x() - light.x(), at.y() - light.y()) > kHandleRadius + 4 && !frameRect().contains(at))
    return QWidget::mousePressEvent(event);
  dragging_ = true;
  drag_start_ = view_.light;
  if (moved) moved(toFrame(at));
  event->accept();
}

void LensDesignerPreview::mouseMoveEvent(QMouseEvent* event) {
  if (!dragging_) {
    const auto light = toWidget(view_.light);
    const auto at = event->position();
    setCursor(std::hypot(at.x() - light.x(), at.y() - light.y()) <= kHandleRadius + 4 ? Qt::SizeAllCursor
                                                                                       : Qt::CrossCursor);
    return;
  }
  if (moved) moved(toFrame(event->position()));
  event->accept();
}

void LensDesignerPreview::mouseReleaseEvent(QMouseEvent* event) {
  if (!dragging_ || event->button() != Qt::LeftButton) return QWidget::mouseReleaseEvent(event);
  dragging_ = false;
  drag_start_.reset();
  if (released) released();
  event->accept();
}

void LensDesignerPreview::mouseDoubleClickEvent(QMouseEvent* event) {
  if (reset) reset();
  event->accept();
}

void LensDesignerPreview::keyPressEvent(QKeyEvent* event) {
  // Escape cancels a drag and returns the light to where the drag started.
  if (event->key() == Qt::Key_Escape && dragging_ && drag_start_) {
    dragging_ = false;
    if (moved) moved(*drag_start_);
    drag_start_.reset();
    if (released) released();
    event->accept();
    return;
  }
  QWidget::keyPressEvent(event);
}
} // namespace vecto::ui::windows
