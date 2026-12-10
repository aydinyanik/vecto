#include "canvas_auto_key_border.hpp"

#include <QtGui/QGuiApplication>

namespace vecto::ui::windows {

namespace {
// Wayland ignores global positions for top-level windows, so a Tool border lands
// wherever the compositor places it. A tooltip-type window becomes an xdg_popup
// positioned relative to the canvas's window instead.
bool wayland_popup() {
  return QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
}

Qt::WindowFlags border_window_flags() {
  return (wayland_popup() ? Qt::ToolTip : Qt::Tool) | Qt::FramelessWindowHint |
         Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus;
}
}  // namespace

CanvasAutoKeyBorder::CanvasAutoKeyBorder(QWidget* canvas)
  : QWidget(canvas, border_window_flags()),
      canvas_(canvas), animation_(this) {
  setObjectName(QStringLiteral("canvasAutoKeyBorder"));
  setAccessibleName(QStringLiteral("Auto Key enabled"));
  setAccessibleDescription(QStringLiteral("Dashed viewport border indicates Auto Key is enabled."));
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_ShowWithoutActivating);
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setFocusPolicy(Qt::NoFocus);
  animation_.setInterval(50);
  animation_.setTimerType(Qt::PreciseTimer);
  connect(&animation_, &QTimer::timeout, this, [this] {
    if (!enabled_ || !isVisible() || !host_visible() || !animate_enabled()) {
      refresh();
      return;
    }
    phase_ += 0.25; // 15 logical pixels/second; dash offsets use pen-width units.
    if (phase_ >= 8.0) phase_ -= 8.0;
    update(ring_);
  });
  watch_hosts();
  // Compositors stack popups above every application, so a Wayland border would
  // float over other apps after Alt+Tab; it shows only while Vecto is active.
  if (wayland_popup())
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this] { schedule_refresh(); });
  qApp->installNativeEventFilter(this);
  hide();
}

CanvasAutoKeyBorder::~CanvasAutoKeyBorder() {
  if (qApp) qApp->removeNativeEventFilter(this);
}

void CanvasAutoKeyBorder::sync(bool enabled, bool reminder, bool isolation) {
  isolation = enabled && isolation;
  reminder = enabled && reminder;
  if (reminder != reminder_ || isolation != isolation_) {
    setAccessibleName(isolation ? QStringLiteral("Isolation Mode enabled") : reminder ? QStringLiteral("Setup Mode on") : QStringLiteral("Auto Key enabled"));
    setAccessibleDescription(isolation
        ? QStringLiteral("Blue dashed viewport border indicates the canvas is isolated.") : reminder
        ? QStringLiteral("Dashed viewport border indicates Bone edits change the rig setup.")
        : QStringLiteral("Dashed viewport border indicates Auto Key is enabled."));
    update(ring_);
  }
  enabled_ = enabled;
  reminder_ = reminder;
  isolation_ = isolation;
  refresh();
}

void CanvasAutoKeyBorder::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setClipRegion(ring_);
  // Shared semantic state colors: red Auto Key, cyan Setup Mode, blue Isolation.
  painter.fillRect(rect(), QColor(isolation_ ? QStringLiteral("#397FBA") : reminder_ ? QStringLiteral("#2A9CC8") : QStringLiteral("#C8444C")));
  if (width() <= 3 || height() <= 3) return;
  QPen stripe(QColor(isolation_ ? QStringLiteral("#79B5E8") : reminder_ ? QStringLiteral("#62C6EA") : QStringLiteral("#E36A70")), 3.0);
  stripe.setCapStyle(Qt::FlatCap);
  stripe.setJoinStyle(Qt::MiterJoin);
  stripe.setDashPattern({4.0, 4.0});
  stripe.setDashOffset(phase_);
  painter.setPen(stripe);
  painter.setBrush(Qt::NoBrush);
  QPainterPath perimeter;
  perimeter.addRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
  painter.drawPath(perimeter);
}

void CanvasAutoKeyBorder::hideEvent(QHideEvent* event) {
  animation_.stop();
  QWidget::hideEvent(event);
}

bool CanvasAutoKeyBorder::eventFilter(QObject* watched, QEvent* event) {
  switch (event->type()) {
    case QEvent::Destroy:
      if (watched == canvas_.data()) canvas_.clear();
      animation_.stop();
      hide();
      return false;
    case QEvent::ParentChange:
      hosts_dirty_ = true;
      animation_.stop();
      hide();
      schedule_refresh();
      break;
    case QEvent::Hide:
      animation_.stop();
      hide();
      schedule_refresh();
      break;
    case QEvent::WindowStateChange:
      if (!host_visible()) {
        animation_.stop();
        hide();
      }
      schedule_refresh();
      break;
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::ShowToParent:
    case QEvent::WindowActivate:
    case QEvent::StyleChange:
    case QEvent::ScreenChangeInternal:
    case QEvent::DevicePixelRatioChange:
      schedule_refresh();
      break;
    default:
      break;
  }
  return false;
}

bool CanvasAutoKeyBorder::nativeEventFilter(const QByteArray&, void* message, qintptr*) {
#ifdef _WIN32
  // Also resume from a static border when Windows re-enables animations.
  if (static_cast<MSG*>(message)->message == WM_SETTINGCHANGE) schedule_refresh();
#else
  Q_UNUSED(message);
#endif
  return false;
}

bool CanvasAutoKeyBorder::host_visible() const {
  if (!canvas_ || canvas_->size().isEmpty()) return false;
  for (auto* host = canvas_.data(); host; host = host->parentWidget()) {
    if (!host->isVisible() || host->isMinimized()) return false;
  }
  return true;
}

bool CanvasAutoKeyBorder::animate_enabled() const {
#ifdef _WIN32
  BOOL enabled = TRUE;
  if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled)
    return false;
#endif
  return style()->styleHint(QStyle::SH_Widget_Animate, nullptr, this) != 0;
}

void CanvasAutoKeyBorder::watch_hosts() {
  for (const auto& host : hosts_)
    if (host) host->removeEventFilter(this);
  hosts_.clear();
  for (auto* host = canvas_.data(); host; host = host->parentWidget()) {
    hosts_.emplace_back(host);
    host->installEventFilter(this);
  }
  hosts_dirty_ = false;
}

void CanvasAutoKeyBorder::schedule_refresh() {
  if (refresh_pending_ || refreshing_) return;
  refresh_pending_ = true;
  // Ancestor events can precede layout/native geometry updates. Coalesce them,
  // and never synchronously reposition an owned window from a host event.
  QTimer::singleShot(0, this, [this] {
    refresh_pending_ = false;
    refresh();
  });
}

void CanvasAutoKeyBorder::refresh() {
  if (refreshing_) return;
  QScopedValueRollback<bool> guard(refreshing_, true);
  if (hosts_dirty_) watch_hosts();
  if (!enabled_ || !host_visible() ||
      (wayland_popup() && QGuiApplication::applicationState() != Qt::ApplicationActive)) {
    animation_.stop();
    hide();
    phase_ = 0.0;
    return;
  }
  // QWidget geometry, global mapping, masks and pen widths are all logical
  // pixels. Qt handles the native window's current screen/device pixel ratio.
  const QRect target(canvas_->mapToGlobal(QPoint(0, 0)), canvas_->size());
  const QRect outer(QPoint(0, 0), target.size());
  const QRect inner = outer.adjusted(3, 3, -3, -3);
  const QRegion ring = QRegion(outer) - (inner.isEmpty() ? QRegion() : QRegion(inner));
  if (ring_ != ring) {
    ring_ = ring;
    setMask(ring_);
  }
  if (geometry() != target) setGeometry(target);
  if (!isVisible()) show();
  if (animate_enabled()) {
    if (!animation_.isActive()) animation_.start();
  } else {
    animation_.stop();
    phase_ = 0.0;
  }
  update(ring_);
}

}  // namespace vecto::ui::windows
