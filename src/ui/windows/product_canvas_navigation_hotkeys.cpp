#include "product_canvas.hpp"
#include "hotkey_preferences.hpp"

namespace vecto::ui::windows {

bool ProductCanvas::handle_navigation_shortcut(QKeyEvent* event) {
  if (event->type() == QEvent::KeyRelease) {
    if (event->isAutoRepeat()) return navigation_held_keys_.contains(event->key());
    return navigation_held_keys_.remove(event->key()) != 0;
  }
  if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) return false;
  const bool camera = camera_navigation_mode_ != CameraNavigationMode::edit;
  for (const auto* id : {"CanvasPan", "CanvasZoom", "CameraLook", "CameraPan", "CameraDolly",
                         "NavigateKeyPan", "NavigateKeyDolly", "NavigateKeyOrbit"}) {
    // The held-key 3D navigation keys work in every camera mode.
    const bool any_mode = id[0] == 'N';
    const bool camera_binding = id[0] == 'C' && id[1] == 'a' && id[2] == 'm';
    if (!any_mode && camera != camera_binding) continue;
    const auto binding = hotkeys().binding(QString::fromLatin1(id));
    if (!binding.key || binding.key != event->key() || binding.modifiers !=
        (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier))) continue;
    if (event->type() == QEvent::KeyPress && !event->isAutoRepeat()) {
      setFocus(Qt::ShortcutFocusReason);
      navigation_held_keys_.insert(event->key());
    }
    event->accept(); return true;
  }
  return false;
}

}  // namespace vecto::ui::windows
