#pragma once
// The 3D Preview panel's viewport (docs/features/procedural-materials.md, section 10): a native
// presenter like the Node Graph Viewer that draws one GltfFrame, rendered live by Filament on
// the shared canvas device (no readback), or traced progressively by the path tracer into the
// presenter's traced layer (MaterialPreviewTracer). Drag orbits, Shift-drag turns the
// environment, the wheel zooms; the canvas's Dolly and Pan buttons (top right) zoom and pan the
// camera by dragging, middle-drag pans, the Zoom key (Z) zooms like the canvas Zoom tool and
// Frame Selected (F) frames the mesh. These are view controls, never authored or saved.

#include "../../renderer/native_composition_presenter.hpp"
#include "material_preview_tracer.hpp"
#include "native_canvas_geometry.hpp"
#include "present_retry.hpp"

#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/spatial_viewport.hpp"

#include <QtCore/QPointF>
#include <QtCore/QTimer>
#include <QtGui/QPaintEngine>
#include <QtWidgets/QWidget>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace vecto::ui::windows {


class MaterialPreviewView final : public QWidget {
 public:
  explicit MaterialPreviewView(QWidget* parent);
  ~MaterialPreviewView() override;

  // The material and mesh to show; the view adds its camera, size and environment rotation.
  // Null shows the empty background.
  void set_frame(std::shared_ptr<const core::GltfFrame> frame);
  // Rendering errors of the live frame, for the panel's message line.
  std::function<void(QString)> failed;
  // The Filament renderer of this view was released (hidden, or replaced by the path tracer):
  // the textures handed to it are gone, and a new renderer needs them again.
  std::function<void()> released;
  // The camera settled after a drag, wheel step, Zoom or framing: the panel saves it.
  std::function<void()> orbit_committed;
  // The renderer drawing the frame: Filament, or the progressive path tracer (built with it only).
  enum class Renderer { filament, path_tracer };
  [[nodiscard]] static bool path_tracer_supported() noexcept;
  void set_renderer(Renderer renderer);
  [[nodiscard]] Renderer renderer() const noexcept { return renderer_; }
  // The Material channel captures (EvaluatedScene::material_channels) the path tracer draws the
  // frame's Material bindings from; unchanged captures keep its textures. Image bindings need none.
  void set_material_channels(const core::EvaluatedScene& scene);
  // The view's camera and environment angle; reset_view() returns to the default framing.
  struct Orbit final {
    double yaw{0.6}, elevation{0.35}, distance{5.5};
    std::array<double, 3> target{};  // the point the camera orbits and looks at (Pan)
    double environment{};
    friend bool operator==(const Orbit&, const Orbit&) = default;
  };
  [[nodiscard]] const Orbit& orbit() const noexcept { return orbit_; }
  void set_orbit(const Orbit& orbit);
  // Centres the mesh and fits it to the view, keeping the orbit's angles (Frame Selected, F).
  void frame_mesh();
  // The frame last handed to the renderer (null before the first), for tests and diagnostics.
  [[nodiscard]] std::shared_ptr<const core::GltfFrame> shown_frame() const { return shown_; }
  [[nodiscard]] core::Uuid owner() const noexcept { return owner_; }
  // Whether the renderer has delivered the newest request.
  [[nodiscard]] bool settled() const;
  // The Path Tracer's totals (MaterialPreviewTracer::Diagnostics); empty before it has traced.
  [[nodiscard]] MaterialPreviewTracer::Diagnostics trace_diagnostics() const;
  QPaintEngine* paintEngine() const override;
  // Explicit smoke-test readback only; ordinary updates stay on the GPU.
  auto captureForDiagnostics() {
    present_timer_.stop();
    presenter_.enable_diagnostic_capture(true);
    present(false);
    auto frame = presenter_.consume_diagnostic_frame();
    presenter_.enable_diagnostic_capture(false);
    return frame;
  }

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void hideEvent(QHideEvent*) override;
  void changeEvent(QEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;
  bool event(QEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void keyReleaseEvent(QKeyEvent*) override;
  void wheelEvent(QWheelEvent*) override;

 private:
  void present(bool interactive = true);
  void rebuild();
  // The path tracer, created on first use; the view's owner names its traced layer.
  MaterialPreviewTracer& tracer();
  // Redraws the unchanged scene for the renderer's new image.
  void redraw();
  void update_overlay();

  renderer::NativeCompositionPresenter presenter_;
  std::unique_ptr<NativeCanvasGeometry> native_geometry_;
  PresentRetry present_retry_{presenter_, [this] { if (failed) failed(QString::fromStdString(presenter_.last_error())); }};
  QTimer present_timer_;
  // Polls the renderer while a request is in flight: its image arrives asynchronously.
  QTimer pending_timer_;
  // The renderer's target size follows a resize once it settles: a new size restarts it.
  QTimer resize_settle_timer_;
  std::shared_ptr<const core::GltfFrame> base_;
  std::shared_ptr<const core::GltfFrame> shown_;
  core::EvaluatedScene scene_;
  renderer::CanvasOverlay overlay_;
  application::PhysicalSize presented_extent_;
  unsigned frame_width_{}, frame_height_{};
  Orbit orbit_;
  std::optional<QPointF> drag_;
  bool drag_environment_{};
  // The canvas's Dolly and Pan buttons, drawn by the overlay without the orientation axes.
  [[nodiscard]] std::optional<core::ViewOrientationGizmo> view_buttons() const;
  void hover_button(core::SpatialViewControl control);
  core::SpatialViewControl hover_button_{};
  core::SpatialViewControl drag_button_{};
  QPointF drag_origin_;
  Orbit drag_start_;
  Qt::MouseButton drag_mouse_{Qt::NoButton};
  // The Zoom key, like the canvas Zoom tool: tap for sticky Zoom (tap again or Escape leaves
  // it), or hold it and drag temporarily. Right/up dollies in, left/down out.
  struct Zoom final {
    bool mode{}, held{}, used{}, active{};
    int key{};
  };
  Zoom zoom_;
  void cancel_zoom();
  [[nodiscard]] QCursor idle_cursor() const;
  QString reported_error_;
  QString reported_notice_;  // renderer::gltf::canvas_frame_notice last shown
  // The newest frame has reached the renderer (been drawn once): only then does the
  // renderer's status describe it.
  bool frame_submitted_{};
  core::Uuid owner_{core::make_uuid_v7()};
  std::uint64_t generation_{};
  Renderer renderer_{Renderer::filament};
  // Destroyed before the presenter it draws into.
  std::unique_ptr<MaterialPreviewTracer> tracer_;
  std::shared_ptr<const core::EvaluatedScene> texture_scene_;
};

}  // namespace vecto::ui::windows
