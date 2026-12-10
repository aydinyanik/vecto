#include "game_character_preview_canvas.hpp"

#include "attribute_help.hpp"
#include "ui_canvas_theme.hpp"
#include "ui_theme_colors.hpp"

#include <QtCore/QEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QResizeEvent>
#include <QtGui/QWheelEvent>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr double kMinimumScale = 0.01;
constexpr double kMaximumScale = 1000;

// Device-pixel BGRA from the renderer adapter as a Qt image of the widget's size.
QImage device_image(std::vector<std::uint8_t> bgra, int width, int height, double device_scale) {
  if (bgra.empty()) return {};
  auto image = QImage(bgra.data(), width, height, width * 4, QImage::Format_ARGB32_Premultiplied).copy();
  image.setDevicePixelRatio(device_scale);
  return image;
}

}  // namespace

GameCharacterPreviewCanvas::GameCharacterPreviewCanvas(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("game_character.preview.view"));
  setFocusPolicy(Qt::StrongFocus);
  setMinimumSize(240, 200);
  setAccessibleName(QStringLiteral("Game Preview"));
  setMouseTracking(true);  // the buttons light up under the pointer
  setCursor(idle_cursor());
}

void GameCharacterPreviewCanvas::set_input(std::optional<renderer::GameCharacterPreviewInput> input) {
  input_ = std::move(input);
  if (input_ && !fitted_) fit(fit_bounds_);
  else refresh();
  // PREVIEW-POLISH: a new frame is drawn here, with the Frame field and the drift line it goes with,
  // so the next paint only shows it; drawn inside the paint it could show a frame behind them.
  if (isVisible()) render_picture();
}

void GameCharacterPreviewCanvas::render_picture() {
  if (!input_) return;
  const double device_scale = devicePixelRatioF();
  const int pixel_width = std::max(1, qRound(width() * device_scale));
  const int pixel_height = std::max(1, qRound(height() * device_scale));
  if (!image_.isNull() && image_.width() == pixel_width && image_.height() == pixel_height) return;
  auto input = *input_;
  input.scale = scale_;
  input.offset = offset_;
  image_ = device_image(renderer::render_game_character_preview(input, std::uint32_t(pixel_width),
                                                                std::uint32_t(pixel_height), device_scale),
                        pixel_width, pixel_height, device_scale);
}

void GameCharacterPreviewCanvas::fit(core::Rect bounds) {
  fit_bounds_ = bounds;
  moved_ = false;
  fitted_ = false;  // fitted again on the next resize or picture when it cannot fit now
  if (bounds.empty() || width() <= 0 || height() <= 0) return refresh();
  // Padding around the character on every side, clear of the buttons at the top right.
  const double padding = std::min(48.0, 0.2 * std::min(width(), height()));
  const double room_x = std::max(1.0, width() - 2 * padding), room_y = std::max(1.0, height() - 2 * padding);
  const double scale = std::min(room_x / bounds.width, room_y / bounds.height);
  scale_ = std::isfinite(scale) && scale > 0 ? std::clamp(scale, kMinimumScale, kMaximumScale) : 1;
  offset_ = {width() / 2.0 - scale_ * (bounds.x + bounds.width / 2),
             height() / 2.0 - scale_ * (bounds.y + bounds.height / 2)};
  fitted_ = true;
  refresh();
}

void GameCharacterPreviewCanvas::set_fit_bounds(core::Rect bounds) {
  if (moved_ && fitted_) {
    fit_bounds_ = bounds;
    return;
  }
  fit(bounds);
}

void GameCharacterPreviewCanvas::refresh() {
  image_ = QImage();
  update();
}

std::optional<core::ViewOrientationGizmo> GameCharacterPreviewCanvas::view_buttons() const {
  if (width() < 80 || height() < 80) return {};
  core::ViewOrientationGizmo buttons;
  buttons.show_axes = false;
  buttons.control_count = 2;  // Dolly (Zoom here), Pan: the 3D Preview's places, down the right edge
  buttons.controls[0] = {width() - 24., 24.};
  buttons.controls[1] = {width() - 24., 60.};
  return buttons;
}

core::SpatialViewControl GameCharacterPreviewCanvas::button_at(QPointF point) const {
  const auto buttons = view_buttons();
  return buttons ? core::hit_spatial_view_control(*buttons, {point.x(), point.y()}) : core::SpatialViewControl::none;
}

void GameCharacterPreviewCanvas::hover_button(core::SpatialViewControl control) {
  if (control == hover_button_) return;
  hover_button_ = control;
  if (!drag_) setCursor(idle_cursor());
  bind_attribute_help(this, control == core::SpatialViewControl::dolly ? QStringLiteral("game_character.preview.zoom")
                            : control == core::SpatialViewControl::pan ? QStringLiteral("game_character.preview.pan")
                                                                       : QStringLiteral("game_character.preview.view"));
  refresh_buttons();
}

void GameCharacterPreviewCanvas::refresh_buttons() {
  buttons_ = QImage();
  update();
}

QCursor GameCharacterPreviewCanvas::idle_cursor() const {
  if (hover_button_ == core::SpatialViewControl::dolly) return QCursor(Qt::SizeVerCursor);
  return QCursor(Qt::OpenHandCursor);
}

void GameCharacterPreviewCanvas::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const qreal radius = ui_corner_radius(6, this);
  const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  const double device_scale = devicePixelRatioF();
  const int pixel_width = std::max(1, qRound(width() * device_scale));
  const int pixel_height = std::max(1, qRound(height() * device_scale));
  if (input_) {
    render_picture();
    QPainterPath clip;
    clip.addRoundedRect(frame, radius, radius);
    painter.setClipPath(clip);
    if (!image_.isNull()) painter.drawImage(QPointF(0, 0), image_);
    // The Zoom and Pan buttons over the picture, drawn by the shared canvas chrome.
    if (const auto buttons = view_buttons()) {
      if (buttons_.isNull() || buttons_.width() != pixel_width || buttons_.height() != pixel_height) {
        const auto lit = drag_ && drag_button_ != core::SpatialViewControl::none ? drag_button_ : hover_button_;
        buttons_ = device_image(renderer::render_game_character_preview_buttons(
                                    *buttons, lit, canvas_theme_palette(), std::uint32_t(pixel_width),
                                    std::uint32_t(pixel_height), device_scale),
                                pixel_width, pixel_height, device_scale);
      }
      if (!buttons_.isNull()) painter.drawImage(QPointF(0, 0), buttons_);
    }
    painter.setClipping(false);
  }
  // The view's border, as the other framed fields.
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(theme_color(QColor::fromRgbF(.28F, .28F, .28F), this), 1));
  painter.drawRoundedRect(frame, radius, radius);
}

void GameCharacterPreviewCanvas::resizeEvent(QResizeEvent* event) {
  buttons_ = QImage();
  // A fitted view fits again; a zoomed or panned one keeps the character's centre where it was.
  if (fitted_ && moved_ && event->oldSize().isValid()) {
    offset_.x += (event->size().width() - event->oldSize().width()) / 2.0;
    offset_.y += (event->size().height() - event->oldSize().height()) / 2.0;
    refresh();
  } else {
    fit(fit_bounds_);
  }
}

void GameCharacterPreviewCanvas::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  // A live theme change: the buttons take the new interface colours.
  if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) refresh_buttons();
}

void GameCharacterPreviewCanvas::wheelEvent(QWheelEvent* event) {
  const double steps = event->angleDelta().y() / 120.0;
  if (steps == 0) return;
  const double scale = std::clamp(scale_ * std::pow(1.2, steps), kMinimumScale, kMaximumScale);
  const auto at = event->position();
  // The point under the pointer stays under it.
  offset_.x = at.x() - (at.x() - offset_.x) * (scale / scale_);
  offset_.y = at.y() - (at.y() - offset_.y) * (scale / scale_);
  scale_ = scale;
  moved_ = true;
  refresh();
  event->accept();
}

void GameCharacterPreviewCanvas::keyPressEvent(QKeyEvent* event) {
  // F frames the whole Action again, as the 3D Preview frames its mesh.
  if (event->key() == Qt::Key_F && event->modifiers() == Qt::NoModifier) {
    fit(fit_bounds_);
    event->accept();
    return;
  }
  QWidget::keyPressEvent(event);
}

void GameCharacterPreviewCanvas::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton) return;
  if (drag_) return event->accept();
  drag_ = event->position();
  drag_mouse_ = event->button();
  // A left press on a button drags it; anywhere else (or the middle button) pans.
  drag_button_ = event->button() == Qt::LeftButton ? button_at(event->position()) : core::SpatialViewControl::none;
  drag_origin_ = event->position();
  drag_scale_ = scale_;
  drag_offset_ = offset_;
  setCursor(drag_button_ == core::SpatialViewControl::dolly ? Qt::SizeVerCursor : Qt::ClosedHandCursor);
  refresh_buttons();
  event->accept();
}

void GameCharacterPreviewCanvas::mouseMoveEvent(QMouseEvent* event) {
  if (!drag_) {
    hover_button(button_at(event->position()));
    return QWidget::mouseMoveEvent(event);
  }
  const auto moved = event->position() - drag_origin_;
  if (drag_button_ == core::SpatialViewControl::dolly) {
    // Measured from the press, as the 3D views' Dolly: drag up zooms in, down out, about the centre.
    const double scale = std::clamp(drag_scale_ * std::exp(std::clamp(-moved.y() * .01, -10., 10.)),
                                    kMinimumScale, kMaximumScale);
    const double centre_x = width() / 2.0, centre_y = height() / 2.0;
    offset_.x = centre_x - (centre_x - drag_offset_.x) * (scale / drag_scale_);
    offset_.y = centre_y - (centre_y - drag_offset_.y) * (scale / drag_scale_);
    scale_ = scale;
  } else {
    // The Pan button and a drag of the view: the character follows the pointer.
    offset_.x = drag_offset_.x + moved.x();
    offset_.y = drag_offset_.y + moved.y();
  }
  drag_ = event->position();
  moved_ = true;
  refresh();
  event->accept();
}

void GameCharacterPreviewCanvas::mouseReleaseEvent(QMouseEvent* event) {
  if (!drag_ || event->button() != drag_mouse_) return;
  drag_.reset();
  drag_mouse_ = Qt::NoButton;
  drag_button_ = core::SpatialViewControl::none;
  hover_button_ = core::SpatialViewControl::none;
  hover_button(button_at(event->position()));
  setCursor(idle_cursor());
  refresh_buttons();
  event->accept();
}

void GameCharacterPreviewCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
  if (button_at(event->position()) != core::SpatialViewControl::none) return event->accept();
  fit(fit_bounds_);
  event->accept();
}

void GameCharacterPreviewCanvas::leaveEvent(QEvent* event) {
  if (!drag_) hover_button(core::SpatialViewControl::none);
  QWidget::leaveEvent(event);
}

}  // namespace vecto::ui::windows
