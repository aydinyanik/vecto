#pragma once
#include "../particle_viewport.hpp"

#include "vecto/application/composition_proof.hpp"
#include "vecto/application/color_sampling.hpp"
#include "vecto/core/evaluator.hpp"
#include "../skia_scene_draw.hpp"
#include "../composition_presenter_types.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct HWND__;
using HWND = HWND__*;

namespace vecto::renderer::windows {

class GpuTerminalLatch final {
 public:
  void trip() noexcept { terminal_.store(true, std::memory_order_release); }
  [[nodiscard]] bool terminal() const noexcept {
    return terminal_.load(std::memory_order_acquire);
  }

 private:
  std::atomic_bool terminal_{};
};

struct ShutdownHresultAccounting {
  std::uint64_t detach_attempts{};
  std::uint64_t detach_failures{};
  std::uint64_t commit_attempts{};
  std::uint64_t commit_failures{};

  void record_detach(bool succeeded) noexcept {
    ++detach_attempts;
    detach_failures += succeeded ? 0U : 1U;
  }
  void record_commit(bool succeeded) noexcept {
    ++commit_attempts;
    commit_failures += succeeded ? 0U : 1U;
  }
  [[nodiscard]] bool safe() const noexcept {
    return detach_failures == 0 && commit_failures == 0;
  }
};

[[nodiscard]] inline bool requires_terminal_gpu_quarantine(
    bool all_fences_completed, const ShutdownHresultAccounting& shutdown) noexcept {
  return !all_fences_completed || !shutdown.safe();
}

// Flip-sequential swap-chain buffers have independent content. A buffer must be
// initialized in full, and global content/view resets invalidate every peer buffer.
[[nodiscard]] inline constexpr bool requires_full_flip_chain_redraw(
    bool buffer_initialized, bool content_reset) noexcept {
  return !buffer_initialized || content_reset;
}

struct RetainedFrameTransform final {
  float scale{1.0F};
  float offset_x{};
  float offset_y{};
};

// Preserve aspect ratio while covering the resized HWND. Cropping a retained frame
// briefly is preferable to stretching artwork or exposing stale Qt backing-store pixels.
[[nodiscard]] inline RetainedFrameTransform retained_frame_aspect_fill(
    vecto::application::PhysicalSize source,
    vecto::application::PhysicalSize destination) noexcept {
  if (source.empty() || destination.empty()) return {};
  const float width_scale =
      static_cast<float>(destination.width) / static_cast<float>(source.width);
  const float height_scale =
      static_cast<float>(destination.height) / static_cast<float>(source.height);
  // The axis that sets the scale fits exactly, so its offset is zero. Computing it
  // as destination - source * scale leaves a rounding residue where the compiler
  // fuses the multiply-subtract.
  if (width_scale >= height_scale) {
    return {width_scale, 0.0F,
            (static_cast<float>(destination.height) -
             static_cast<float>(source.height) * width_scale) * 0.5F};
  }
  return {height_scale,
          (static_cast<float>(destination.width) -
           static_cast<float>(source.width) * height_scale) * 0.5F,
          0.0F};
}

class WindowsCompositionPresenter final {
 public:
  WindowsCompositionPresenter();
  ~WindowsCompositionPresenter();
  WindowsCompositionPresenter(const WindowsCompositionPresenter&) = delete;
  WindowsCompositionPresenter& operator=(const WindowsCompositionPresenter&) = delete;

  [[nodiscard]] bool initialize(HWND canvas_hwnd,
                                vecto::application::PhysicalSize initial_size,
                                std::uint64_t hwnd_epoch);
  [[nodiscard]] bool preview_resize(vecto::application::PhysicalSize requested);
  [[nodiscard]] bool commit_resize(vecto::application::PhysicalSize requested, bool interactive = false);
  // Interaction (default): waits for the frame-latency slot, so the caller then
  // samples the newest input. Playback: returns at once; submit waits just
  // before drawing the back buffer, with two frames queued.
  [[nodiscard]] bool wait_for_present_slot();
  void set_playback_pacing(bool playback) noexcept;
  void set_particle_viewport(ParticleViewport) noexcept {} // Particle Vulkan viewport is Linux-only.
  [[nodiscard]] bool submit(const vecto::core::EvaluatedScene& scene,
                             vecto::core::CanvasCamera camera = {},
                             double logical_width = 0.0, double logical_height = 0.0,
                             double device_scale = 1.0,
                             std::optional<vecto::renderer::CanvasOverlay> overlay = std::nullopt);
  // Per-window preview only; no evaluator submission or working-surface redraw.
  [[nodiscard]] bool set_exposure(float stops);
  // Native expose only: re-presents the retained working image and overlay
  // without redrawing the scene. False when no frame for this view is retained.
  [[nodiscard]] bool present_last_frame(double logical_width, double logical_height, double device_scale);
  // Canvas view rotation is presented on Linux only (TODO_WINDOWS.md); the
  // canvas disables its rotate and flip commands while this is false.
  static constexpr bool supports_view_rotation() noexcept { return false; }
  void set_view_rotation(vecto::core::CanvasViewRotation, bool = true) noexcept {}
  // Explicit sampling only; at most four batches of 1024 pixels. Never waits for the GPU.
  [[nodiscard]] vecto::application::ColorSampleRequest request_working_samples(
      const std::vector<vecto::application::ColorSamplePoint>& points);
  void poll_working_samples();
  // Retain one working image for live-preview sampling; release at gesture end.
  [[nodiscard]] bool begin_color_sample_snapshot(const std::vector<core::EffectSelection>& effects = {});
  void end_color_sample_snapshot();
  // True when frames remain ready to render right away (the fill ran out of its time budget).
  bool service_playback_cache();
  // The canvas shows another project: drops every retained frame, tile and renderer cache.
  void document_changed();
  // Idle only. D3D12 Ganesh stores compiled shaders directly; nothing to hand over.
  void store_pipeline_cache() noexcept {}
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

}  // namespace vecto::renderer::windows
