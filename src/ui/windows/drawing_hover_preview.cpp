#include "drawing_hover_preview.hpp"
#include "drawing_thumbnails.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QLabel>
#include <algorithm>

namespace vecto::ui::windows {

namespace {
bool wayland_popup() {
  return QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
}
}  // namespace

DrawingHoverPreview::DrawingHoverPreview(DrawingThumbnails& thumbnails, int height, Side side)
    : thumbnails_(thumbnails), height_(height), side_(side) {}

DrawingHoverPreview::~DrawingHoverPreview() { delete label_; }

void DrawingHoverPreview::show(const core::Uuid& drawing, QPoint global) {
  // Compositors stack popups above every application, so on Wayland the preview
  // shows only while Vecto is active; the next hover brings it back.
  if (wayland_popup() && QGuiApplication::applicationState() != Qt::ApplicationActive) {
    hide();
    return;
  }
  // Ignores the pointer, so a preview clamped under it never takes the hover away.
  if (!label_) {
    label_ = new QLabel(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput);
    if (wayland_popup()) {
      QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, label_, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) hide();
      });
    }
  }
  global_ = global;
  if (drawing == drawing_ && label_->isVisible()) {
    label_->move(position());
    return;
  }
  // Read on each new drawing, so a theme change applies to the next preview.
  const auto style = QStringLiteral("QLabel { background: %1; border: 1px solid %2; padding: 3px; }")
      .arg(neutral_theme_color(QColor(QStringLiteral("#202020"))).name(), neutral_theme_color(QColor(QStringLiteral("#555555"))).name());
  if (label_->styleSheet() != style) label_->setStyleSheet(style);
  drawing_ = drawing;
  refresh();
}

QPoint DrawingHoverPreview::position() const {
  auto position = side_ == Side::left ? global_ + QPoint(-16 - label_->width(), 16) : global_ + QPoint(16, 16);
  if (const auto* screen = QGuiApplication::screenAt(global_)) {
    const auto area = screen->availableGeometry();
    position.setX(std::clamp(position.x(), area.left(), std::max(area.left(), area.right() - label_->width())));
    position.setY(std::clamp(position.y(), area.top(), std::max(area.top(), area.bottom() - label_->height())));
  }
  return position;
}

void DrawingHoverPreview::hide() {
  drawing_ = {};
  if (label_) label_->hide();
}

void DrawingHoverPreview::refresh() {
  if (!label_ || drawing_.text().empty()) return;
  const auto pixmap = thumbnails_.thumbnail(drawing_, height_);
  // Until its image loads, no other drawing's image stands in for it.
  if (pixmap.isNull()) {
    label_->hide();
    return;
  }
  label_->setPixmap(pixmap);
  label_->adjustSize();
  label_->move(position());
  label_->show();
}

}  // namespace vecto::ui::windows
