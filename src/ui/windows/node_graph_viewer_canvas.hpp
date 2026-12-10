#pragma once
#include "../../renderer/native_composition_presenter.hpp"
#include "present_retry.hpp"
#include "../../evaluation/graph_viewer_scene.hpp"
#include "node_graph_viewer.hpp"
#include "native_canvas_geometry.hpp"
#include <QtCore/QTimer>
#include <QtGui/QHideEvent>
#include <QtGui/QPaintEngine>
#include <QtGui/QPaintEvent>
#include <QtGui/QResizeEvent>
#include <QtGui/QWindow>

namespace vecto::ui::windows {
// A native sibling of the graph view: no QGraphicsProxyWidget GPU readback.
class NodeGraphViewerCanvas final : public QWidget {
 public:
  explicit NodeGraphViewerCanvas(QWidget* parent);
  ~NodeGraphViewerCanvas() override;
  std::function<void(QString)> failed;
  void setValue(const std::optional<core::GraphValue>& value);
  QPaintEngine* paintEngine() const override;
  [[nodiscard]] auto metrics() const noexcept { return presenter_.metrics(); }
  // Explicit smoke-test readback only; ordinary Viewer updates stay on the GPU.
  auto captureForDiagnostics() {
    present_timer_.stop(); resize_settle_timer_.stop();
    presenter_.enable_diagnostic_capture(true); present(false);
    auto frame = presenter_.consume_diagnostic_frame(); presenter_.enable_diagnostic_capture(false); return frame;
  }
 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void hideEvent(QHideEvent*) override;
 private:
  void present(bool interactive = true);
  renderer::NativeCompositionPresenter presenter_;
  // Disconnect native lifecycle callbacks before the presenter is destroyed.
  std::unique_ptr<NativeCanvasGeometry> native_geometry_;
  PresentRetry present_retry_{presenter_, [this] { if (failed) failed(QString::fromStdString(presenter_.last_error())); }};
  QTimer present_timer_;
  QTimer resize_settle_timer_;
  core::EvaluatedScene scene_;
  renderer::CanvasOverlay overlay_;
  application::PhysicalSize presented_extent_;
  core::Uuid owner_{core::make_uuid_v7()};
  std::uint64_t generation_{};
};
} // namespace vecto::ui::windows
