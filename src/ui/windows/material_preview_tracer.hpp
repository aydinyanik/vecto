#pragma once
// The 3D Preview panel's Path Tracer renderer (docs/features/procedural-materials.md, section 10,
// MAT-007b). The view's private GltfFrame is traced progressively by the canvas path tracer's render
// worker: the frame's glTF primitives are the traced objects with their materials and textures, and
// its camera, size and environment preset make the request. The image reaches the view presenter's
// traced layer through the GPU ring (no readback) when the NVIDIA interop exists, else as host pixels
// from the worker. A new camera or size restarts accumulation; nothing here waits for the worker.
// View state only: never authored, saved or animated.

#include "../../renderer/native_composition_presenter.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/gltf_frame.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace vecto::ui::windows {

class MaterialPreviewTracer final {
 public:
  // `owner` names the traced layer the view's scene draws (decorate()). `refresh` runs on the UI
  // thread when a traced image reached the presenter's layer: present the scene again. `report`
  // receives each new error for the panel's message line, and an empty text once an image shows.
  MaterialPreviewTracer(renderer::NativeCompositionPresenter& presenter, const core::Uuid& owner,
                        std::function<void()> refresh, std::function<void(const std::string&)> report);
  ~MaterialPreviewTracer();
  MaterialPreviewTracer(const MaterialPreviewTracer&) = delete;
  MaterialPreviewTracer& operator=(const MaterialPreviewTracer&) = delete;

  // Built with the path tracer (VECTO_HAS_SOLID_RENDER).
  [[nodiscard]] static bool supported() noexcept;
  // Traces `frame` (its camera, size and environment rotation set by the view) drawn over `world`,
  // the view's rectangle in scene coordinates. `content` is the frame without the view's camera:
  // the same content keeps the worker's scene, and only a camera or size change restarts the film.
  // Null hides the image.
  void trace(std::shared_ptr<const core::GltfFrame> frame, const std::shared_ptr<const core::GltfFrame>& content,
             core::Rect world);
  // The scene whose Material channel captures (EvaluatedScene::material_channels) and artboard items
  // feed the frame's artboard texture bindings. Image bindings need none.
  void set_texture_scene(std::shared_ptr<const core::EvaluatedScene> scene);
  // Adds the traced image of `owner`'s tracer to `scene`: a 3D Layer drawn over `world`. Until an
  // image arrives (or with no tracer) it draws nothing.
  static void decorate(core::EvaluatedScene& scene, const core::Uuid& owner, core::Rect world);
  // The newest request shows at full resolution.
  [[nodiscard]] bool settled() const;
  // Totals over the traced images shown so far, for tests and diagnostics.
  struct Diagnostics {
    // Mesh accelerations the renderer built, over all requests.
    std::uint64_t mesh_rebuilds{};
    // Time the newest request's scene took to reach the renderer.
    double scene_upload_ms{};
    // Samples of the image now shown.
    unsigned samples{};
    // Requests whose content changed (mesh, textures, environment): each starts its image
    // over. A camera or size change is not counted.
    std::uint64_t restarts{};
  };
  [[nodiscard]] Diagnostics diagnostics() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace vecto::ui::windows
