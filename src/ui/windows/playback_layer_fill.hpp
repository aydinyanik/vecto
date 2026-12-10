#pragma once
// The playback cache fill's 3D Layer bodies (renderer/playback_layer_bodies.hpp): a second,
// non-presenting FilamentLayerController that the idle cache fill drives one frame at a time.
// Full Frames of a document with 3D Layers are so drawn by the viewport's Filament renderer
// while the viewport path tracer is off, at Canvas Zoom and on the Output grid (display-only).
//
// UI thread only, and it never blocks it: an unfinished body reports `pending` and the idle
// tick asks again. Only settled bodies are handed out (no build, refinement or particle
// simulation in work). The controller holds its own Filament engines, render targets and
// particle simulations (several GB of GPU memory with 3D Particle Systems), so it exists only
// while frames ask for bodies: created by the first prepare(), dropped by suspend() once the
// fill stopped asking, on another document or session, and with this object.
#include "../../renderer/playback_layer_bodies.hpp"
#include <memory>

namespace vecto::ui::windows {
class PlaybackLayerFill final : public renderer::PlaybackLayerBodies {
 public:
  PlaybackLayerFill();
  ~PlaybackLayerFill() override;
  PlaybackLayerFill(const PlaybackLayerFill&) = delete;
  PlaybackLayerFill& operator=(const PlaybackLayerFill&) = delete;
  // The canvas's working view for Canvas Zoom frames: the projection and pixel size the
  // presenter's working image is drawn with. Set before each cache service.
  void set_canvas_view(const core::CanvasProjection& projection, unsigned pixel_width, unsigned pixel_height);
  [[nodiscard]] renderer::PlaybackLayerBodyState prepare(const core::PlaybackFrameKey& frame,
      const std::shared_ptr<const core::PlaybackScene>& scene, const renderer::PlaybackOutputTarget* output,
      renderer::Layer3DDrawProvider& provider) override;
  // At the start of every cache idle tick: the bodies in work pause until the tick's
  // prepare() (the fill yields to interaction and playback), and the controller is dropped
  // once no frame asked for bodies for a few seconds.
  void suspend();
  // GPU memory runs low: drops the controller at once. Filling waits meanwhile and creates
  // it again afterwards; after the second drop for one document revision its frames stay
  // uncached until the next edit, because the controller's own memory is the likely cause.
  void release_for_memory();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::ui::windows
