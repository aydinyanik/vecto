#include "color_key_sliders.hpp"
#include "attribute_help.hpp"
#include "ui_theme_colors.hpp"
#include <QtGui/QMouseEvent>
#include <QtGui/QWindow>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::ui::windows {

namespace {
constexpr double range = 140.0, thickness = 12.0, gap = 12.0;
constexpr double ring = 2.0, hairline = 1.0, marker_radius = 9.0, faint_marker_radius = 4.0;
constexpr double margin = marker_radius + ring + hairline + 1.0;
// Inactive channels stay readable but clearly secondary.
constexpr double faint_opacity = .3;
// Matches the spatial viewport's orientation gizmo inset from the canvas edge.
constexpr int corner_padding = 16;

// The ring is the panel surface and the hairline its border, so the sliders read as interface
// chrome in every theme while the ramps show authored colors.
void ring_pens(QPainter& painter, const auto& draw) {
  painter.setPen(QPen(theme_color(QColor(0x51, 0x54, 0x4b)), 2.0 * (ring + hairline)));
  draw();
  painter.setPen(QPen(theme_color(QColor(0x20, 0x21, 0x1e)), 2.0 * ring));
  draw();
}

void set_ramp(QLinearGradient& gradient, const std::vector<QColor>& ramp) {
  for (std::size_t i = 0; i < ramp.size(); ++i)
    gradient.setColorAt(ramp.size() > 1 ? double(i) / double(ramp.size() - 1) : 0.0, ramp[i]);
}

QSize floater_size(bool upright) {
  const double across = 2.0 * margin + color_key_channel_count * thickness + (color_key_channel_count - 1) * gap;
  const double along = 2.0 * margin + range + thickness;
  const QSize size(int(std::ceil(across)), int(std::ceil(along)));
  return upright ? size : size.transposed();
}

// Catalogued help IDs and their hover titles, indexed by ColorKeyChannel.
constexpr std::array<const char*, color_key_channel_count> slider_help{
    "ColorKeyHue", "ColorKeySaturation", "ColorKeyLightness"};
constexpr std::array<const char*, color_key_channel_count> slider_names{"Hue", "Saturation", "Lightness"};
}  // namespace

// A tooltip-type window is an xdg_popup on Wayland, so it stays where the canvas puts it, and it
// never takes keyboard focus from the canvas. It starts input-transparent, like during a C hold.
ColorKeySliders::ColorKeySliders(QWidget* parent, ColorKeySliderCallbacks callbacks)
    : QWidget(parent, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput),
      callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("FreeformColorHud"));
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setAttribute(Qt::WA_ShowWithoutActivating);
  setFocusPolicy(Qt::NoFocus);
  setMouseTracking(true);
  setFixedSize(floater_size(true));
}

// Input transparency must reach the surface too: on Wayland a pen over a C-hold HUD would
// otherwise leave the canvas. The platform window updates its input region in place.
void ColorKeySliders::set_interactive(bool interactive) {
  if (interactive_ == interactive) return;
  interactive_ = interactive;
  setAttribute(Qt::WA_TransparentForMouseEvents, !interactive);
  if (auto* window = windowHandle()) window->setFlag(Qt::WindowTransparentForInput, !interactive);
  else setWindowFlag(Qt::WindowTransparentForInput, !interactive);
  if (!interactive) {
    dragging_.reset();
    hovering_ = false;
    hover(std::nullopt);
    update();
  }
}

void ColorKeySliders::set_state(ColorKeySlidersState state) {
  state_ = std::move(state);
  for (auto& value : state_.values) value = std::clamp(value, 0.0, 1.0);
  if (size() != floater_size(state_.upright)) setFixedSize(floater_size(state_.upright));
  update();
}

void ColorKeySliders::dock() {
  const auto* anchor = parentWidget();
  if (!anchor) return;
  const QPoint at = anchor->mapToGlobal(QPoint(anchor->width() - width() - corner_padding,
                                               anchor->height() - height() - corner_padding));
  if (pos() != at) move(at);
}

QRectF ColorKeySliders::slider_rect(std::size_t index) const noexcept {
  const double across = margin + double(index) * (thickness + gap);
  // Upright sliders stand left to right; flat ones stack top to bottom.
  if (state_.upright) return {across, margin, thickness, range + thickness};
  return {margin, across, range + thickness, thickness};
}

QPointF ColorKeySliders::value_point(std::size_t index, double value) const noexcept {
  const QRectF slider = slider_rect(index);
  // Upright sliders rise from the bottom; flat ones run left to right.
  if (state_.upright) return {slider.center().x(), slider.bottom() - thickness / 2 - value * range};
  return {slider.left() + thickness / 2 + value * range, slider.center().y()};
}

std::optional<std::size_t> ColorKeySliders::slider_at(QPointF point) const noexcept {
  for (std::size_t i = 0; i < color_key_channel_count; ++i) {
    // Half the gap on each side and the marker's reach past the ends still count.
    const QRectF reach = state_.upright ? slider_rect(i).adjusted(-gap / 2, -marker_radius, gap / 2, marker_radius)
                                        : slider_rect(i).adjusted(-marker_radius, -gap / 2, marker_radius, gap / 2);
    if (reach.contains(point)) return i;
  }
  return std::nullopt;
}

double ColorKeySliders::value_at(std::size_t index, QPointF point) const noexcept {
  const QPointF low = value_point(index, 0.0);
  const double along = state_.upright ? low.y() - point.y() : point.x() - low.x();
  return std::clamp(along / range, 0.0, 1.0);
}

void ColorKeySliders::hover(std::optional<std::size_t> slider) {
  if (slider == hovered_) return;
  hovered_ = slider;
  if (slider) {
    bind_attribute_help(this, QString::fromLatin1(slider_help[*slider]), {},
                        QString::fromLatin1(slider_names[*slider]));
  }
  else clear_attribute_help(this);
}

void ColorKeySliders::mousePressEvent(QMouseEvent* event) {
  event->accept();
  if (!interactive_ || event->button() != Qt::LeftButton || dragging_) return;
  const auto slider = slider_at(event->position());
  if (!slider || !callbacks_.press || !callbacks_.press(static_cast<ColorKeyChannel>(*slider))) return;
  dragging_ = slider;
  if (callbacks_.drag) callbacks_.drag(value_at(*slider, event->position()));
}

void ColorKeySliders::mouseMoveEvent(QMouseEvent* event) {
  event->accept();
  if (!interactive_) return;
  if (!dragging_) {
    set_hovered(true);
    hover(slider_at(event->position()));
    return;
  }
  if (callbacks_.drag) callbacks_.drag(value_at(*dragging_, event->position()));
}

void ColorKeySliders::mouseReleaseEvent(QMouseEvent* event) {
  event->accept();
  if (!dragging_ || event->button() != Qt::LeftButton) return;
  if (callbacks_.drag) callbacks_.drag(value_at(*dragging_, event->position()));
  dragging_.reset();
  if (callbacks_.release) callbacks_.release();
}

void ColorKeySliders::set_hovered(bool hovered) {
  hovered = hovered && interactive_;
  if (hovering_ == hovered) return;
  hovering_ = hovered;
  update();
}

// Pen hover arrives as tablet moves, which Qt then turns into mouse moves when they are ignored.
bool ColorKeySliders::event(QEvent* event) {
  if (event->type() == QEvent::TabletMove || event->type() == QEvent::HoverMove) set_hovered(true);
  return QWidget::event(event);
}

void ColorKeySliders::enterEvent(QEnterEvent* event) {
  set_hovered(true);
  QWidget::enterEvent(event);
}

void ColorKeySliders::leaveEvent(QEvent* event) {
  if (!dragging_) hover(std::nullopt);
  set_hovered(false);
  QWidget::leaveEvent(event);
}

// A hidden floater drops its drag; the canvas ends or cancels the edit itself.
void ColorKeySliders::hideEvent(QHideEvent* event) {
  dragging_.reset();
  hovering_ = false;
  hover(std::nullopt);
  QWidget::hideEvent(event);
}

QPointF ColorKeySliders::surface_point() const noexcept {
  const auto active = static_cast<std::size_t>(state_.active);
  // The end farther from the marker, just outside the capsule's edge.
  const bool low_end = state_.values[active] > .5;
  const QPointF end = value_point(active, low_end ? 0.0 : 1.0);
  const double outward = thickness / 2 + ring / 2;
  if (state_.upright) return end + QPointF(0.0, low_end ? outward : -outward);
  return end + QPointF(low_end ? -outward : outward, 0.0);
}

void ColorKeySliders::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const auto active = static_cast<std::size_t>(state_.active);
  // Pointing at or dragging the resting sliders shows all three at full strength.
  const bool all_opaque = interactive_ && (hovering_ || dragging_);
  // The active slider paints last, so its marker overlaps a neighbor rather than the reverse.
  std::array<std::size_t, color_key_channel_count> order{};
  std::size_t next = 0;
  for (std::size_t i = 0; i < color_key_channel_count; ++i)
    if (i != active) order[next++] = i;
  order[next] = active;
  for (const std::size_t i : order) {
    const bool is_active = i == active;
    painter.setOpacity(is_active || all_opaque ? 1.0 : faint_opacity);
    const QRectF slider = slider_rect(i);
    QPainterPath capsule;
    const qreal radius = ui_corner_radius(thickness / 2, this);
    capsule.addRoundedRect(slider, radius, radius);
    painter.setBrush(Qt::NoBrush);
    ring_pens(painter, [&] { painter.drawPath(capsule); });
    painter.setPen(Qt::NoPen);
    QLinearGradient ramp(value_point(i, 0.0), value_point(i, 1.0));
    set_ramp(ramp, state_.ramps[i]);
    painter.fillPath(capsule, ramp);
    const QPointF marker = value_point(i, state_.values[i]);
    painter.setBrush(Qt::NoBrush);
    if (!is_active) {
      ring_pens(painter, [&] { painter.drawEllipse(marker, faint_marker_radius, faint_marker_radius); });
      continue;
    }
    ring_pens(painter, [&] { painter.drawEllipse(marker, marker_radius, marker_radius); });
    painter.setPen(Qt::NoPen);
    painter.setBrush(state_.current);
    painter.drawEllipse(marker, marker_radius - ring, marker_radius - ring);
    if (state_.add) {
      // Shift held on the brush ink: releasing adds the color to the Color Set.
      const QPointF badge = marker + QPointF(marker_radius + 3.0, -marker_radius - 3.0);
      constexpr double badge_radius = 6.0, arm = 3.0;
      painter.setBrush(Qt::NoBrush);
      ring_pens(painter, [&] { painter.drawEllipse(badge, badge_radius, badge_radius); });
      painter.setPen(Qt::NoPen);
      painter.setBrush(theme_color(QColor(QStringLiteral("#D6924E"))));
      painter.drawEllipse(badge, badge_radius - ring, badge_radius - ring);
      painter.setPen(QPen(theme_color(QColor(0x20, 0x21, 0x1e)), 1.6, Qt::SolidLine, Qt::RoundCap));
      painter.drawLine(badge - QPointF(arm, 0), badge + QPointF(arm, 0));
      painter.drawLine(badge - QPointF(0, arm), badge + QPointF(0, arm));
    }
  }
}

}  // namespace vecto::ui::windows
