#include "color_component_slider.hpp"

#include "color_picker_support.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QHideEvent>
#include <QtGui/QLinearGradient>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>

namespace vecto::ui::windows {

ColorComponentSlider::ColorComponentSlider(QWidget* parent)
  : QSlider(Qt::Horizontal, parent),
      pointer_updates_(this, [this](QPointF point) { setFromPosition(point.x()); }) {
  setRange(0, 1000);
  setFocusPolicy(Qt::StrongFocus);
  setMinimumHeight(30);
}

void ColorComponentSlider::configure(application::ColorModel model, application::ColorChannels channels,
               int component, double minimum, double maximum, core::ColorProfile gamut,
               double offset, double factor, std::optional<core::Color> source) {
  model_ = model; channels_ = channels; component_ = component; gamut_ = gamut;
  minimum_ = minimum; maximum_ = maximum;
  offset_ = offset; factor_ = factor; source_ = source;
  update();
}

core::Color ColorComponentSlider::preview_color(application::ColorChannels channels) const {
  auto color = application::color_from_channels(channels, model_, gamut_);
  switch (model_) {
    case application::ColorModel::rgb:
    case application::ColorModel::hwb:
    case application::ColorModel::hsl:
    case application::ColorModel::hsv:
      color = core::color_in_space(color, core::profile_color_space(gamut_, true));
      color.red = color.red * factor_ + offset_;
      color.green = color.green * factor_ + offset_;
      color.blue = color.blue * factor_ + offset_;
      break;
    case application::ColorModel::oklch:
    case application::ColorModel::lab:
    case application::ColorModel::cmyk:
      break;
  }
  return color;
}

void ColorComponentSlider::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  constexpr double handle_margin = 9.0;
  const QRectF groove(handle_margin, height() / 2.0 - 8.0,
                      std::max(1.0, width() - handle_margin * 2.0), 16.0);
  const qreal groove_radius = ui_corner_radius(7, this);
  QPainterPath clip;
  clip.addRoundedRect(groove, groove_radius, groove_radius);
  QPainterPath gamut_marks;
  const auto mark_gamut = [&](core::Color color, double left, double right) {
    if (application::color_gamut_fit(color, gamut_) == application::GamutFit::inside) return;
    gamut_marks.addRect(QRectF(groove.left() + left * groove.width(), groove.bottom() - 4.0,
                              (right - left) * groove.width(), 4.0));
  };
  painter.save();
  painter.setClipPath(clip);
  if (component_ == 3) {
    constexpr int checker = 6;
    for (int y = 0; y < height(); y += checker) for (int x = 0; x < width(); x += checker)
      painter.fillRect(QRect(x, y, checker, checker),
                       theme_color(((x / checker + y / checker) & 1) ? QColor("#726D74") : QColor("#39363B")));
    auto source = source_ ? *source_ : preview_color(channels_);
    source.alpha = 1.0;
    auto opaque = qt_color(source);
    opaque.setAlphaF(1.0);
    auto transparent = opaque;
    transparent.setAlphaF(0.0);
    QLinearGradient gradient(groove.topLeft(), groove.topRight());
    gradient.setColorAt(0.0, transparent);
    gradient.setColorAt(1.0, opaque);
    painter.fillRect(groove, gradient);
    mark_gamut(source, 0.0, 1.0);
  } else {
    QLinearGradient gradient(groove.topLeft(), groove.topRight());
    for (int stop = 0; stop <= 12; ++stop) {
      auto varied = channels_;
      (component_ == 4 ? varied.black : varied.values[static_cast<std::size_t>(component_)]) =
          minimum_ + (maximum_ - minimum_) * stop / 12.0;  // Component 4 is CMYK K.
      const auto color = preview_color(varied);
      gradient.setColorAt(stop / 12.0, qt_color(color));
      mark_gamut(color, std::max(0.0, (stop - .5) / 12.0), std::min(1.0, (stop + .5) / 12.0));
    }
    painter.fillRect(groove, gradient);
  }
  painter.fillPath(gamut_marks, theme_color(QColor("#151515")));
  painter.fillPath(gamut_marks, QBrush(theme_color(QColor("#F3A65A")), Qt::BDiagPattern));
  painter.restore();
  painter.setPen(QPen(theme_color(QColor("#0E0F0E")), 1)); painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(groove, groove_radius, groove_radius);
  const double ratio = (value() - minimum()) / static_cast<double>(maximum() - minimum());
  const double x = groove.left() + ratio * groove.width();
  painter.setPen(QPen(theme_color(QColor("#151515")), 4)); painter.setBrush(theme_color(QColor("#F3A65A")));
  painter.drawRoundedRect(QRectF(x - 5, groove.top() - 3, 10, groove.height() + 6),
                          ui_corner_radius(5, this), ui_corner_radius(5, this));
  painter.setPen(QPen(theme_color(QColor("#F7C999")), 2)); painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(QRectF(x - 4, groove.top() - 2, 8, groove.height() + 4),
                          ui_corner_radius(4, this), ui_corner_radius(4, this));
}

void ColorComponentSlider::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) { event->ignore(); return; }
  pointer_updates_.begin_gesture();
  setSliderDown(true);
  event->accept();
  setFromPosition(event->position().x());
}

void ColorComponentSlider::mouseMoveEvent(QMouseEvent* event) {
  if (!isSliderDown() || !event->buttons().testFlag(Qt::LeftButton)) return;
  // Preview can evaluate and present a scene. Keep only the newest pointer
  // sample while that work occupies the GUI thread, just like canvas drags.
  pointer_updates_.offer(event->position());
  event->accept();
}

void ColorComponentSlider::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !isSliderDown()) return;
  event->accept();
  pointer_updates_.flush(event->position());
  setSliderDown(false);
}

void ColorComponentSlider::hideEvent(QHideEvent* event) {
  pointer_updates_.discard();
  setSliderDown(false);
  QSlider::hideEvent(event);
}

void ColorComponentSlider::setFromPosition(double x) {
  constexpr double handle_margin = 9.0;
  const double usable = std::max(1.0, width() - handle_margin * 2.0);
  setValue(qRound(std::clamp((x - handle_margin) / usable, 0.0, 1.0) * maximum()));
}

}  // namespace vecto::ui::windows
