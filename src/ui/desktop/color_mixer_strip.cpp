#include "color_mixer_strip.hpp"

#include "../windows/ui_theme_colors.hpp"

#include <QtCore/QLineF>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QHelpEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QTabletEvent>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QToolTip>

#include <algorithm>
#include <cmath>

namespace vecto_desktop {
namespace {
using vecto::application::ColorMixer;
using vecto::application::kColorMixerHeight;
using vecto::application::kColorMixerWidth;
namespace core = vecto::core;

QColor display_color(const core::Color& color) {
  const auto srgb = core::color_in_space(color, core::ColorSpace::srgb);
  return QColor::fromRgbF(static_cast<float>(std::clamp(srgb.red, 0.0, 1.0)),
                          static_cast<float>(std::clamp(srgb.green, 0.0, 1.0)),
                          static_cast<float>(std::clamp(srgb.blue, 0.0, 1.0)));
}

// OKLab lightness as gray, matching the mixer's value view.
QColor value_color(const core::Color& color) {
  const auto c = core::color_in_space(color, core::ColorSpace::linear_srgb);
  const double l = std::cbrt(.4122214708 * c.red + .5363325363 * c.green + .0514459929 * c.blue);
  const double m = std::cbrt(.2119034982 * c.red + .6806995451 * c.green + .1073969566 * c.blue);
  const double s = std::cbrt(.0883024619 * c.red + .2817188376 * c.green + .6299787005 * c.blue);
  const double lightness = .2104542553 * l + .7936177850 * m - .0040720468 * s;
  const auto gray = core::color_in_space({lightness * lightness * lightness, lightness * lightness * lightness,
                                          lightness * lightness * lightness, 1, core::ColorSpace::linear_srgb},
                                         core::ColorSpace::srgb);
  const auto v = static_cast<float>(std::clamp(gray.red, 0.0, 1.0));
  return QColor::fromRgbF(v, v, v);
}
}  // namespace

ColorMixerStrip::ColorMixerStrip(vecto::application::ColorMixer& mixer, Callbacks callbacks, QWidget* parent)
    : QWidget(parent), mixer_(mixer), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("ColorMixerStrip"));
  setAccessibleName(QStringLiteral("Color Mixer"));
  setFocusPolicy(Qt::NoFocus);
  setMouseTracking(true);
  setAcceptDrops(true);
  setAttribute(Qt::WA_TabletTracking, true);
  setCursor(Qt::CrossCursor);
  clock_.start();
}

core::Point ColorMixerStrip::surface_point(QPointF position) const {
  return {position.x() * kColorMixerWidth / std::max(width(), 1), position.y() * kColorMixerHeight / std::max(height(), 1)};
}

std::optional<std::pair<int, int>> ColorMixerStrip::cell_at(QPointF position) const {
  if (!mixer_.view.grid || !rect().contains(position.toPoint())) return std::nullopt;
  const int rows = mixer_.view.rows, columns = ColorMixer::grid_columns(rows);
  return std::pair{std::clamp(static_cast<int>(position.x() * columns / std::max(width(), 1)), 0, columns - 1),
                   std::clamp(static_cast<int>(position.y() * rows / std::max(height(), 1)), 0, rows - 1)};
}

QRect ColorMixerStrip::cell_rect(int column, int row) const {
  const int rows = mixer_.view.rows, columns = ColorMixer::grid_columns(rows);
  // Shared integer edges: cells meet exactly, with no gaps or overlaps.
  const int x0 = ColorMixer::cell_edge(column, columns, width()), x1 = ColorMixer::cell_edge(column + 1, columns, width());
  const int y0 = ColorMixer::cell_edge(row, rows, height()), y1 = ColorMixer::cell_edge(row + 1, rows, height());
  return {x0, y0, x1 - x0, y1 - y0};
}

void ColorMixerStrip::paintEvent(QPaintEvent*) {
  using vecto::ui::windows::theme_color;
  QPainter painter(this);
  // Bare board is interface chrome; the paint is artwork and never themed.
  painter.fillRect(rect(), theme_color(QColor(QStringLiteral("#15181B"))));
  if (mixer_.view.grid) {
    const int rows = mixer_.view.rows, columns = ColorMixer::grid_columns(rows);
    for (int row = 0; row < rows; ++row)
      for (int column = 0; column < columns; ++column)
        if (const auto color = mixer_.cell_color(rows, column, row))
          painter.fillRect(cell_rect(column, row), mixer_.view.value ? value_color(*color) : display_color(*color));
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (int row = 0; row < rows; ++row)
      for (int column = 0; column < columns; ++column)
        if (mixer_.pin_at(rows, column, row)) {
          // A corner notch marks a pinned cell; dark edge plus light fill reads on any paint.
          const auto cell = cell_rect(column, row);
          QPainterPath notch;
          notch.moveTo(cell.right() + 1 - 7, cell.top());
          notch.lineTo(cell.right() + 1, cell.top());
          notch.lineTo(cell.right() + 1, cell.top() + 7);
          notch.closeSubpath();
          painter.fillPath(notch, QColor(255, 255, 255, 230));
          painter.strokePath(notch, QPen(QColor(0, 0, 0, 140), 1));
        }
    painter.setRenderHint(QPainter::Antialiasing, false);
    if (hover_ && drag_ == Drag::none)
      if (const auto cell = cell_at(*hover_)) {
        painter.setPen(QPen(QColor(0, 0, 0, 150), 1));
        painter.drawRect(cell_rect(cell->first, cell->second).adjusted(0, 0, -1, -1));
        painter.setPen(QPen(QColor(255, 255, 255, 220), 1));
        painter.drawRect(cell_rect(cell->first, cell->second).adjusted(1, 1, -2, -2));
      }
    return;
  }
  if (image_.isNull() || image_revision_ != mixer_.revision() || image_value_ != mixer_.view.value) {
    std::vector<std::uint8_t> pixels;
    mixer_.composite_rgba8(pixels, mixer_.view.value);
    image_ = QImage(pixels.data(), kColorMixerWidth, kColorMixerHeight, kColorMixerWidth * 4,
                    QImage::Format_RGBA8888).copy();
    image_revision_ = mixer_.revision();
    image_value_ = mixer_.view.value;
  }
  painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
  painter.drawImage(QRectF(rect()), image_);
  if (hover_ && underMouse()) {
    // Brush outline with a dark halo, readable over any paint.
    painter.setRenderHint(QPainter::Antialiasing, true);
    const double radius = mixer_.view.brush_radius * width() / kColorMixerWidth;
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 120), 2));
    painter.drawEllipse(*hover_, radius, radius);
    painter.setPen(QPen(QColor(255, 255, 255, 200), 1));
    painter.drawEllipse(*hover_, radius, radius);
  }
}

void ColorMixerStrip::press(QPointF position, Qt::KeyboardModifiers modifiers, double) {
  press_position_ = position;
  if (modifiers.testFlag(Qt::AltModifier)) {
    // Alt samples, and keeps sampling while dragged.
    drag_ = Drag::sampling;
    pick_at(position, false);
    return;
  }
  smear_ = modifiers.testFlag(Qt::ShiftModifier);
  drag_ = Drag::pending;
}

void ColorMixerStrip::move(QPointF position, double pressure) {
  hover_ = position;
  if (drag_ == Drag::sampling) {
    pick_at(position, false);
    update();
    return;
  }
  if (drag_ == Drag::pending && QLineF(press_position_, position).length() >= QApplication::startDragDistance()) {
    // Painting starts where the press was, so the first dab is not lost to the threshold.
    drag_ = Drag::painting;
    using vecto::application::ColorMixerStroke;
    const auto kind = smear_ ? ColorMixerStroke::smear : mixer_.view.wet ? ColorMixerStroke::mix : ColorMixerStroke::soft;
    mixer_.begin_stroke(kind, surface_point(press_position_), pressure, seconds(),
                        callbacks_.ink ? callbacks_.ink() : core::Color{}, mixer_.view.brush_radius);
  }
  if (drag_ == Drag::painting) mixer_.stroke_to(surface_point(position), pressure, seconds());
  update();
}

void ColorMixerStrip::release(QPointF position) {
  // A Shift press that never became a smear is a Shift+click: it toggles the Color Set.
  if (drag_ == Drag::pending) pick_at(press_position_, true, smear_);
  if (drag_ == Drag::sampling) pick_at(position, true);
  if (drag_ == Drag::painting) {
    mixer_.stroke_to(surface_point(position), 1, seconds());
    mixer_.end_stroke();
    if (callbacks_.changed) callbacks_.changed();
  }
  drag_ = Drag::none;
  update();
}

void ColorMixerStrip::pick_at(QPointF position, bool final, bool toggle_color_set) {
  position.setX(std::clamp(position.x(), 0.0, width() - 1.0));
  position.setY(std::clamp(position.y(), 0.0, height() - 1.0));
  std::optional<core::Color> color;
  core::Uuid swatch;
  if (const auto cell = cell_at(position)) {
    const int rows = mixer_.view.rows;
    color = mixer_.cell_color(rows, cell->first, cell->second);
    if (const auto* pin = mixer_.pin_at(rows, cell->first, cell->second)) swatch = pin->swatch;
  } else {
    const auto at = surface_point(position);
    color = mixer_.color_at(at.x, at.y);
  }
  if (!color) return;
  if (toggle_color_set && callbacks_.toggle_color_set) {
    callbacks_.toggle_color_set(*color, swatch);
    return;
  }
  if (callbacks_.pick) callbacks_.pick(*color, swatch, final);
}

void ColorMixerStrip::mousePressEvent(QMouseEvent* event) {
  if (tablet_) { event->accept(); return; }
  if (event->button() != Qt::LeftButton) { QWidget::mousePressEvent(event); return; }
  press(event->position(), event->modifiers(), 1);
  event->accept();
}

void ColorMixerStrip::mouseMoveEvent(QMouseEvent* event) {
  if (tablet_) { event->accept(); return; }
  move(event->position(), 1);
}

void ColorMixerStrip::mouseReleaseEvent(QMouseEvent* event) {
  if (tablet_ || event->button() != Qt::LeftButton) { event->accept(); return; }
  release(event->position());
}

void ColorMixerStrip::tabletEvent(QTabletEvent* event) {
  // Pen input keeps its pressure; side buttons fall back to the synthesized
  // mouse events (context menu).
  if (event->type() == QEvent::TabletPress && event->button() != Qt::LeftButton) {
    event->ignore();
    return;
  }
  if (event->type() == QEvent::TabletPress) {
    tablet_ = true;
    press(event->position(), event->modifiers(), event->pressure());
  } else if (event->type() == QEvent::TabletMove) {
    if (tablet_ && drag_ != Drag::none) move(event->position(), std::max(event->pressure(), .05));
    else { hover_ = event->position(); update(); }
  } else if (event->type() == QEvent::TabletRelease && tablet_) {
    // A release can arrive with no button while pressure is still reported
    // (popup-boundary sequence in src/ui/AGENTS.md); either way the stroke ends.
    release(event->position());
    tablet_ = false;
  }
  event->accept();
}

void ColorMixerStrip::wheelEvent(QWheelEvent* event) {
  const double steps = event->angleDelta().y() / 120.0;
  if (steps == 0) { event->ignore(); return; }
  mixer_.view.brush_radius = std::clamp(mixer_.view.brush_radius * std::pow(1.15, steps), 3.0, 48.0);
  update();
  if (callbacks_.changed) callbacks_.changed();
  event->accept();
}

void ColorMixerStrip::leaveEvent(QEvent* event) {
  hover_.reset();
  update();
  QWidget::leaveEvent(event);
}

void ColorMixerStrip::contextMenuEvent(QContextMenuEvent* event) {
  if (drag_ != Drag::none) return;
  if (callbacks_.context_menu) callbacks_.context_menu(event->globalPos(), cell_at(event->pos()));
  event->accept();
}

void ColorMixerStrip::dragEnterEvent(QDragEnterEvent* event) {
  if (callbacks_.dropped_color && callbacks_.dropped_color(event->mimeData())) event->acceptProposedAction();
}

void ColorMixerStrip::dragMoveEvent(QDragMoveEvent* event) {
  if (callbacks_.dropped_color && callbacks_.dropped_color(event->mimeData())) event->acceptProposedAction();
}

void ColorMixerStrip::dropEvent(QDropEvent* event) {
  const auto color = callbacks_.dropped_color ? callbacks_.dropped_color(event->mimeData()) : std::nullopt;
  if (!color) return;
  mixer_.add_dab(surface_point(event->position()), *color, mixer_.view.brush_radius);
  update();
  if (callbacks_.changed) callbacks_.changed();
  event->acceptProposedAction();
}

bool ColorMixerStrip::event(QEvent* event) {
  if (event->type() == QEvent::ToolTip) {
    auto* help = static_cast<QHelpEvent*>(event);
    std::optional<core::Color> color;
    QString detail;
    if (const auto cell = cell_at(help->pos())) {
      color = mixer_.cell_color(mixer_.view.rows, cell->first, cell->second);
      if (const auto* pin = mixer_.pin_at(mixer_.view.rows, cell->first, cell->second)) {
        const auto name = pin->swatch.empty() || !callbacks_.swatch_name ? QString{} : callbacks_.swatch_name(pin->swatch);
        detail = name.isEmpty() ? QStringLiteral(" · Pinned") : QStringLiteral(" · Swatch: %1").arg(name);
      }
    } else {
      const auto at = surface_point(help->pos());
      color = mixer_.color_at(at.x, at.y);
    }
    if (color) QToolTip::showText(help->globalPos(), QString::fromStdString(core::color_hex(*color)) + detail, this);
    else QToolTip::showText(help->globalPos(),
                            QStringLiteral("Click picks · Alt-drag samples · Drag paints the brush color (Wet mixes it in) · "
                                           "Shift-click adds to the Color Set · Shift-drag smears · Wheel sizes the mixer brush · Hold C to sample anywhere"),
                            this);
    return true;
  }
  return QWidget::event(event);
}

}  // namespace vecto_desktop
