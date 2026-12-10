// Z zoom in the Node Graph editor, like the canvas Zoom tool (canvas_zoom_gesture.cpp): tap
// the Zoom key for sticky Zoom (tap again or Escape to leave it), or hold it and drag
// temporarily. Dragging right/up zooms in and left/down zooms out around the pressed point,
// within the graph's wheel-zoom limits. Navigation only: the graph is never edited.
#include "node_graph_canvas.hpp"

#include "canvas_zoom_gesture.hpp"
#include "hotkey_preferences.hpp"
#include "../tablet_input.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
// The wheel zoom's limits (NodeGraphCanvas::wheelEvent).
constexpr double kMinimumZoom = 0.25;
constexpr double kMaximumZoom = 2.5;
}  // namespace

bool NodeGraphCanvas::zoomKey(QKeyEvent* event) {
  const bool engaged = zoom_.mode || zoom_.active;
  if (event->key() == Qt::Key_Escape && engaged) {
    if (event->type() == QEvent::KeyPress) cancelZoom();
    event->accept();
    return true;
  }
  if (event->type() == QEvent::KeyRelease) {
    if (!zoom_.held || event->key() != zoom_.key) return false;
    if (!event->isAutoRepeat()) {
      zoom_.held = false;
      // A drag while holding the key was temporary Zoom; a tap stays sticky.
      if (zoom_.used) {
        zoom_.mode = false;
        if (!zoom_.active) unsetCursor();
      }
    }
    event->accept();
    return true;
  }
  if (!hotkeys().matches(QStringLiteral("ZoomTool"), *event)) return false;
  if (!event->isAutoRepeat() && !zoom_.active && !dragging_ && !panning_ && !wire_ && !marquee_) {
    if (zoom_.mode && !zoom_.held) {
      // Tapping the key again leaves sticky Zoom.
      cancelZoom();
    } else {
      zoom_.mode = true;
      zoom_.held = true;
      zoom_.used = false;
      zoom_.key = event->key();
      setCursor(canvas_zoom_cursor());
    }
  }
  event->accept();
  return true;
}

bool NodeGraphCanvas::zoomPointer(QMouseEvent* event) {
  if ((!zoom_.mode && !zoom_.active) || panning_) return false;
  if (!zoom_.active && event->type() != QEvent::MouseMove && event->button() != Qt::LeftButton) return false;
  if (vecto::ui::TabletInput::parked_pointer(*event)) return true;
  const auto position = event->position();
  if (event->type() == QEvent::MouseButtonPress && event->button() == Qt::LeftButton && !zoom_.active) {
    zoom_.used = true;
    zoom_.active = true;
    zoom_.start = position;
    zoom_.anchor = mapToScene(position.toPoint());
    zoom_.start_center = mapToScene(viewport()->rect().center());
    zoom_.start_scale = transform().m11();
    // The same latest-sample pointer scheduling as pan and node drags.
    pointer_updates_.begin_gesture();
  } else if (event->type() == QEvent::MouseMove && zoom_.active) {
    pointer_updates_.offer(position);
  } else if (event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton && zoom_.active) {
    pointer_updates_.flush(position);
    zoom_.active = false;
    if (!zoom_.mode) unsetCursor();
  }
  event->accept();
  return true;
}

void NodeGraphCanvas::applyZoom(QPointF position) {
  const auto zoom = std::clamp(zoom_.start_scale * canvas_zoom_factor(position - zoom_.start), kMinimumZoom, kMaximumZoom);
  setTransform(QTransform::fromScale(zoom, zoom));
  // Keep the pressed point fixed under the cursor, as the wheel does.
  centerOn(mapToScene(viewport()->rect().center()) + zoom_.anchor - mapToScene(zoom_.start.toPoint()));
}

void NodeGraphCanvas::cancelZoom() {
  if (!zoom_.mode && !zoom_.active) return;
  if (zoom_.active) {
    pointer_updates_.discard();
    setTransform(QTransform::fromScale(zoom_.start_scale, zoom_.start_scale));
    centerOn(zoom_.start_center);
  }
  zoom_ = {};
  unsetCursor();
}

void NodeGraphCanvas::keyReleaseEvent(QKeyEvent* event) {
  if (zoomKey(event)) return;
  QGraphicsView::keyReleaseEvent(event);
}

}  // namespace vecto::ui::windows
