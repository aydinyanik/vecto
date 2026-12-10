#pragma once
#include "../particles_3d_draw.hpp"
#include "vecto/application/composition_proof.hpp"
#include "vecto/application/color_sampling.hpp"
#include "vecto/color/proof_transform.hpp"
#include "vecto/color/display_transform.hpp"
#include "vecto/core/evaluator.hpp"
#include "../composition_presenter_types.hpp"
#include "../skia_scene_draw.hpp"
#include "../skia_traced_layer.hpp"
#include "../hdr_display_mapping.hpp"
#include "linux_native_canvas.hpp"
#include "linux_presentation_feedback.hpp"
#include "wayland_playback_heartbeat.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace vecto::renderer {
class PlaybackLayerBodies;
}
namespace vecto::renderer::linux_platform {
class LinuxCompositionPresenter final {
 public:
  LinuxCompositionPresenter();
  // Diagnostic only; enable before initialize to use FIFO and precise present IDs.
  void enable_presentation_feedback() noexcept;
  void observe_presentation_submissions(std::function<void(std::uint64_t)> observer);
  [[nodiscard]] PresentationFeedbackStatus poll_presentation_feedback();
  ~LinuxCompositionPresenter();
  LinuxCompositionPresenter(const LinuxCompositionPresenter&) = delete;
  LinuxCompositionPresenter& operator=(const LinuxCompositionPresenter&) = delete;

  [[nodiscard]] bool initialize(const LinuxNativeCanvas& canvas,
                                vecto::application::PhysicalSize initial_size,
                                std::uint64_t hwnd_epoch);
  [[nodiscard]] bool preview_resize(vecto::application::PhysicalSize requested);
  // Interactive commits reuse surface capacity; idle commits trim large excess.
  // Viewport pixels remain 1:1. Follow with submit() using the updated view.
  [[nodiscard]] bool commit_resize(vecto::application::PhysicalSize requested, bool interactive = false);
  // Interaction (default): never blocks. A frame still in flight, or no free
  // swapchain image, defers the next present (see presentation_pending()).
  // Playback: returns at once; submit waits for one of two frame slots and
  // acquires a presentation image before recording the next frame.
  [[nodiscard]] bool wait_for_present_slot();
  // Called once when a present is deferred; the owner then calls
  // retry_pending_presentation() until presentation_pending() is false.
  void set_present_deferred_callback(std::function<void()> callback);
  [[nodiscard]] bool presentation_pending() const noexcept;
  // Presents the newest submitted scene if the slot is free. False on failure.
  [[nodiscard]] bool retry_pending_presentation();
  void set_playback_pacing(bool playback) noexcept;
  void set_particle_viewport(ParticleViewport viewport) noexcept;
  [[nodiscard]] bool submit(const vecto::core::EvaluatedScene& scene,
                             vecto::core::CanvasCamera camera = {},
                             double logical_width = 0.0, double logical_height = 0.0,
                             double device_scale = 1.0,
                             std::optional<vecto::renderer::CanvasOverlay> overlay = std::nullopt);
  // Display-only canvas view rotation/mirror about the viewport center, applied
  // to the next submitted or re-presented frame. `settled` is false during a
  // rotate gesture so passing through 0 degrees keeps the enlarged working image.
  static constexpr bool supports_view_rotation() noexcept { return true; }
  // The next submitted scene only pans or zooms the document already shown. Its frame may show
  // the last sharp picture at the new view while its effect rasters render over several frames.
  void note_navigation() noexcept;
  // The next submitted scene is the Final picture of the one shown. Its frames go to the GPU in
  // pieces and yield to input (skia_refinement_yield.hpp); an abandoned frame keeps the shown
  // picture and calls the abandoned callback, after which the caller may announce it again.
  void note_refinement() noexcept;
  void set_refinement_abandoned_callback(std::function<void()> callback);
  void set_view_rotation(vecto::core::CanvasViewRotation rotation, bool settled = true) noexcept;
  // Renderer-owned, premultiplied linear F16 image on shared_canvas_context().
  // Technical composition seam: bypasses scene drawing, never defines hierarchy semantics.
  // The caller composes artwork first; this applies the normal display transform and native present.
  [[nodiscard]] bool submit_composed_image(sk_sp<SkImage> image);
  // The 3D path tracer's layer, composited over the scene and under the overlay in
  // every presented frame (null removes it). Takes effect with the next presentation;
  // present_last_frame() shows a new traced frame without redrawing the scene.
  void set_traced_layer(std::shared_ptr<TracedLayer> layer) noexcept;
  // Per-window preview only; no evaluator submission or working-surface redraw.
  [[nodiscard]] bool set_exposure(float stops);
  // ICC-002 per-window presentation: null presents the pinned sRGB encoding. A
  // qualified monitor transform replaces (never follows) that encoding; the working
  // image, scene, samples and exports are unaffected.
  [[nodiscard]] bool set_display_transform(std::shared_ptr<const color::DisplayTransform> transform);
  // HDR-001 per-window preview: Auto presents scRGB when the Wayland display has
  // HDR headroom; SDR keeps the sRGB encoding. Recreates the swapchain on change.
  [[nodiscard]] bool set_hdr_preference(HdrPreference preference);
  // The user's peak (cd/m²) for the monitor showing this canvas; none follows the
  // display's report. False for nonfinite/nonpositive values or a failed present.
  [[nodiscard]] bool set_hdr_peak_override(std::optional<float> nits);
  [[nodiscard]] HdrOutputStatus hdr_status() const;
  // Dispatches display-change events (output moves, HDR toggles) and re-presents
  // when the output mode or mapping changed. True when it changed.
  [[nodiscard]] bool poll_display_output();
  // ICC-004 per-window soft proof: a null LUT presents unproofed. The proof LUT runs
  // on working pixels before the display transform above; nothing else changes.
  [[nodiscard]] bool set_proof(color::ProofPresentation proof);
  // Native expose only: re-presents the retained working image and overlay
  // without redrawing the scene. False when no frame for this view is retained.
  [[nodiscard]] bool present_last_frame(double logical_width, double logical_height, double device_scale);
  // Explicit sampling only; at most four batches of 1024 pixels. Never waits for the GPU.
  [[nodiscard]] vecto::application::ColorSampleRequest request_working_samples(
      const std::vector<vecto::application::ColorSamplePoint>& points);
  void poll_working_samples();
  // Retain one working image for live-preview sampling; release at gesture end.
  [[nodiscard]] bool begin_color_sample_snapshot(const std::vector<core::EffectSelection>& effects = {});
  void end_color_sample_snapshot();
  // True when frames remain ready to render right away (the fill ran out of its time budget).
  // `bodies` (borrowed for this call) builds the 3D Layer bodies of Full Frames the fill draws
  // while the Filament viewport layer is shown (playback_layer_bodies.hpp).
  bool service_playback_cache(PlaybackLayerBodies* bodies = nullptr);
  // Releases the GPU images of frames and fill units that have finished. Ganesh frees them only
  // when asked; without this call they stay until the next frame or cache fill starts, which
  // after a view change is about a second later (8-11 GB for large effect stacks). Never waits.
  void release_finished_gpu_work();
  // The canvas shows another project, or GPU memory runs low (core::GpuMemoryPressure): drops every
  // retained frame, tile and renderer cache and purges the shared context's unused GPU resources.
  void document_changed();
  // Idle only: hands new Vulkan pipeline cache data to the persistent shader cache.
  void store_pipeline_cache();
  [[nodiscard]] std::string playback_view(core::CanvasCamera, double, double, double, const CanvasOverlay*) const;
  void set_playback_output_target(std::optional<PlaybackOutputTarget>);
  [[nodiscard]] std::uint64_t working_color_revision() const;
  // Explicit diagnostics only: this performs a synchronous GPU readback.
  void enable_diagnostic_capture(bool enabled) noexcept;
  [[nodiscard]] std::optional<DiagnosticGpuFrame> consume_diagnostic_frame();
  void simulate_safe_hresult_failure_for_proof();
  void suspend_zero_extent() noexcept;
  [[nodiscard]] PresenterMetrics shutdown() noexcept;

  [[nodiscard]] bool healthy() const noexcept;
  [[nodiscard]] const std::string& last_error() const noexcept;
  [[nodiscard]] PresenterMetrics metrics() const noexcept;
  // app_textures: also measure the textures the app owns outside Ganesh's budget (walks every
  // resource of the context: diagnostics, not the per-second budget refresh).
  [[nodiscard]] PresenterResources resources(bool app_textures = false) const noexcept;
  [[nodiscard]] static bool process_gpu_terminal() noexcept;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}
