#include "native_canvas_geometry.hpp"
#include <QtGui/QPlatformSurfaceEvent>
#ifdef __linux__
#include <QtGui/QGuiApplication>
#include <QtGui/qguiapplication_platform.h>
#include <QtGui/qpa/qplatformnativeinterface.h>
#include <QtWidgets/private/qapplication_p.h>
#include "../tablet_input.hpp"
#endif

namespace vecto::ui::windows {
namespace {
void synchronize_input_surface(QWidget& canvas, QWindow& native) {
#ifdef __linux__
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
    // A renderer subsurface must not become a second tablet proximity target.
    // Qt's parent window still hit-tests the canvas QWidget and delivers its
    // native tablet events, including pressure; only the Wayland surface is
    // input-transparent, not the widget.
    native.setFlag(Qt::WindowTransparentForInput, !canvas.isWindow());
  }
#else
  (void)canvas;
  (void)native;
#endif
}

#ifdef __linux__
bool same_cursor(const QCursor& a, const QCursor& b) {
  return a.shape() == b.shape() && (a.shape() != Qt::BitmapCursor ||
      (a.pixmap().cacheKey() == b.pixmap().cacheKey() && a.hotSpot() == b.hotSpot()));
}

// The input-transparent canvas surface never has pointer or pen focus; its
// native parent's surface does, so Qt delivers the canvas's input from there.
// Qt's widget dispatch still assumes a native child gets its own input: with no
// button held it gives moves over the canvas to the top-level widget, and it
// applies the cursors of the canvas and its alien children to the canvas's own
// window, where Wayland never shows them. Deliver those hover moves (with
// enter/leave) to the widget under the pointer, and mirror canvas cursors onto
// the native parent while the pointer is over the canvas.
class WaylandCanvasPointer final : public QObject {
 public:
  explicit WaylandCanvasPointer(QWidget& canvas) : QObject(&canvas), canvas_(canvas) {
    qApp->installEventFilter(this);
  }

 private:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (!watched->isWidgetType()) return false;
    auto* widget = static_cast<QWidget*>(watched);
    switch (event->type()) {
      case QEvent::MouseMove: return deliver_hover(*widget, *static_cast<QMouseEvent*>(event));
      case QEvent::Leave:
        if (widget == canvas_.window()) leave_canvas(QPointF(vecto::ui::TabletInput::cursor_position()));
        return false;
      case QEvent::Enter: case QEvent::CursorChange: break;
      default: return false;
    }
    if (widget != &canvas_ && !canvas_.isAncestorOf(widget)) return false;
    // Qt hands the left widget's cursor to the parent window after Enter.
    if (event->type() == QEvent::Enter) QTimer::singleShot(0, this, [this] { apply(); });
    else apply();
    return false;
  }

  bool deliver_hover(QWidget& receiver, QMouseEvent& event) {
    auto* root = canvas_.window();
    if (event.buttons() != Qt::NoButton || receiver.window() != root || canvas_.isWindow()) return false;
    const QPointF point = receiver.mapTo(root, event.position());
    auto* hit = root->childAt(point);
    if (!hit || (hit != &canvas_ && !canvas_.isAncestorOf(hit))) {
      leave_canvas(event.globalPosition());
      return false;
    }
    if (&receiver != root) return false;
    if (hovered_ != hit) {
      QApplicationPrivate::dispatchEnterLeave(hit, hovered_ ? hovered_.data() : root, event.globalPosition());
      hovered_ = hit;
    }
    QMouseEvent translated(event.type(), hit->mapFrom(root, point), event.scenePosition(),
                           event.globalPosition(), event.button(), event.buttons(), event.modifiers(),
                           event.source(), event.pointingDevice());
    translated.setTimestamp(event.timestamp());
    QWidget* no_button_down = nullptr;
    QApplicationPrivate::sendMouseEvent(hit, &translated, hit, root, &no_button_down, hovered_);
    event.setAccepted(translated.isAccepted());
    return true;
  }

  void leave_canvas(QPointF global) {
    // Qt itself leaves the canvas when its last receiver was the canvas (after a press).
    if (hovered_ && hovered_->underMouse())
      QApplicationPrivate::dispatchEnterLeave(canvas_.window(), hovered_, global);
    hovered_ = nullptr;
  }

  void apply() {
    if (canvas_.isWindow() || !canvas_.isVisible()) return;
    auto* parent = canvas_.nativeParentWidget();
    auto* target = parent ? parent->windowHandle() : nullptr;
    const QPoint local = canvas_.mapFromGlobal(vecto::ui::TabletInput::cursor_position());
    if (!target || !canvas_.rect().contains(local)) return;
    // Match Qt: the nearest widget with its own cursor up to the canvas, else the arrow.
    QCursor cursor;
    for (auto* widget = canvas_.childAt(local); widget && widget != &canvas_;
         widget = widget->parentWidget()) {
      if (widget->internalWinId()) return;  // A native child shows its own cursor.
      if (widget->testAttribute(Qt::WA_SetCursor)) {
        if (widget->isEnabled()) cursor = widget->cursor();
        return set(*target, cursor);
      }
    }
    if (canvas_.testAttribute(Qt::WA_SetCursor) && canvas_.isEnabled()) cursor = canvas_.cursor();
    set(*target, cursor);
  }

  static void set(QWindow& target, const QCursor& cursor) {
    if (!same_cursor(target.cursor(), cursor)) target.setCursor(cursor);
  }

  QWidget& canvas_;
  QPointer<QWidget> hovered_;
};
#endif
}  // namespace

renderer::NativeCanvasTarget native_canvas_target(QWidget& canvas) {
  const auto id = canvas.winId();
#ifdef __linux__
  if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
    auto* native = QGuiApplication::platformNativeInterface();
    void* surface = native && canvas.windowHandle()
        ? native->nativeResourceForWindow("surface", canvas.windowHandle()) : nullptr;
    return {0, wayland->display(), surface};
  }
  return {static_cast<std::uintptr_t>(id), nullptr, nullptr};
#else
  // Windows: the Vulkan swapchain presents on the canvas's own native child HWND.
  renderer::NativeCanvasTarget target;
  target.win32_window = reinterpret_cast<void*>(id);
  return target;
#endif
}

std::unique_ptr<NativeCanvasGeometry> NativeCanvasGeometry::install(
    QWidget& canvas, renderer::NativeCompositionPresenter& presenter) {
#ifdef __linux__
  canvas.setAttribute(Qt::WA_DontCreateNativeAncestors);
  linux_platform::install_canvas_background(canvas);
  auto geometry = std::unique_ptr<NativeCanvasGeometry>(
      new NativeCanvasGeometry(canvas, presenter));
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland")))
    new WaylandCanvasPointer(canvas);
  return geometry;
#else
  // Windows keeps native ancestors, so Qt positions the canvas HWND itself. The
  // geometry object only releases the swapchain before Qt destroys that HWND.
  return std::unique_ptr<NativeCanvasGeometry>(new NativeCanvasGeometry(canvas, presenter));
#endif
}

void NativeCanvasGeometry::synchronize(QWidget& canvas) {
#ifdef __linux__
  auto* native = canvas.windowHandle();
  auto* parent = canvas.nativeParentWidget();
  if (!native) return;
  synchronize_input_surface(canvas, *native);
  if (!parent || !canvas.isVisible()) return;
  const QRect desired(canvas.mapTo(parent, QPoint{}), canvas.size());
  if (native->geometry() != desired) native->setGeometry(desired);
#else
  (void)canvas;
#endif
}

NativeCanvasGeometry::NativeCanvasGeometry(
    QWidget& canvas, renderer::NativeCompositionPresenter& presenter)
  : QObject(&canvas), canvas_(canvas), presenter_(presenter) {
  sync_.setSingleShot(true);
  connect(&sync_, &QTimer::timeout, this, [this] {
    if (parents_changed_) observe_parents();
    synchronize();
  });
  observe_parents();
  observe_window();
}

void NativeCanvasGeometry::observe_parents() {
  for (const auto& widget : watched_) if (widget) widget->removeEventFilter(this);
  watched_.clear(); parents_changed_ = false;
  for (auto* widget = &canvas_; widget; widget = widget->parentWidget()) {
    widget->installEventFilter(this); watched_.push_back(widget);
    if (widget->isWindow()) break;
  }
}

void NativeCanvasGeometry::synchronize() {
  observe_window();
  synchronize(canvas_);
}

void NativeCanvasGeometry::observe_window() {
  auto* native = canvas_.windowHandle();
  if (native == native_) return;
  if (native_) native_->removeEventFilter(this);
  disconnect(visibility_connection_);
  native_ = native;
  if (native_) {
    native_->installEventFilter(this);
    // Qt emits this before Wayland destroys the wl_surface on hide.
    visibility_connection_ = connect(native_, &QWindow::visibleChanged, this,
        [this](bool visible) {
          if (!visible) (void)presenter_.shutdown();
        }, Qt::DirectConnection);
    synchronize_input_surface(canvas_, *native_);
  }
}

bool NativeCanvasGeometry::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::ParentAboutToChange ||
      (watched == native_ && event->type() == QEvent::PlatformSurface &&
       static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() ==
           QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)) {
    (void)presenter_.shutdown();
  }
#ifdef __linux__
  if (watched == native_ && !canvas_.isWindow() &&
      (event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
    // Layout owns the child's logical rect. An old X11 ConfigureNotify after
    // an alien ancestor moved must not feed its old native-parent coordinates
    // back into QWidgetWindow and move the child out of its layout.
    if (!sync_.isActive()) sync_.start(0);
    return true;
  }
#endif
  if (watched == &canvas_ && event->type() == QEvent::WinIdChange) observe_window();
  switch (event->type()) {
    case QEvent::ParentChange:
      parents_changed_ = true;
      [[fallthrough]];
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::WinIdChange:
      if (!sync_.isActive()) sync_.start(0);
      break;
    case QEvent::Paint:
      if (watched == &canvas_) synchronize();
      break;
    default: break;
  }
  return false;
}

}  // namespace vecto::ui::windows
