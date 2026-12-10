#pragma once

#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QWindow>
#include <QtWidgets/QWidget>
#include "../../renderer/native_composition_presenter.hpp"
#include <memory>
#include <vector>
#ifdef __linux__
#include "../linux/window_background.hpp"
#endif

namespace vecto::ui::windows {

// The native drawable a canvas presenter initializes on; creates the native
// window if needed. Linux: the native Wayland surface, or the X11 window id.
[[nodiscard]] renderer::NativeCanvasTarget native_canvas_target(QWidget& canvas);

// Keep the raster shell out of the native-window hierarchy. Qt 6.8's XCB
// backend synchronizes with X11 on every native child setGeometry(). With alien
// ancestors, their moves do not reposition native descendants automatically;
// map the canvas to its actual native parent once the layout turn has settled.
class NativeCanvasGeometry final : public QObject {
 public:
  [[nodiscard]] static std::unique_ptr<NativeCanvasGeometry> install(
      QWidget& canvas, renderer::NativeCompositionPresenter& presenter);

  ~NativeCanvasGeometry() override = default;

  static void synchronize(QWidget& canvas);

 private:
  NativeCanvasGeometry(QWidget& canvas, renderer::NativeCompositionPresenter& presenter);

  void observe_parents();

  void synchronize();

  void observe_window();

  bool eventFilter(QObject* watched, QEvent* event) override;

  QWidget& canvas_;
  renderer::NativeCompositionPresenter& presenter_;
  QPointer<QWindow> native_;
  QMetaObject::Connection visibility_connection_;
  QTimer sync_;
  std::vector<QPointer<QWidget>> watched_;
  bool parents_changed_{};
};

}  // namespace vecto::ui::windows
