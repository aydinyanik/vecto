#pragma once
// Offline (Final output) path tracing of one frozen request: the traced layer of an
// exported frame (docs/features/solids-3d.md, "Output"). Synchronous on the caller's
// worker (the output job thread), never the UI. Deterministic: full resolution from
// the first sample, a fixed sample sequence, the request's settings (sample ceiling,
// adaptive threshold and minimum, bounces, Denoise) and no time-based policy.
#include "solid_frame_input.hpp"
#include "display.hpp"
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::solid {
struct OfflineOptions {
  // NVIDIA / OptiX when available (automatic), with the CPU / Embree fallback.
  PreviewDevice device{PreviewDevice::automatic};
  // Caps the request's sample ceiling (Draft previews); nullopt: the ceiling itself.
  std::optional<unsigned> sample_limit;
  // Completed samples of `target`, called on the caller's thread between samples.
  std::function<void(unsigned samples, unsigned target)> progress;
};
struct OfflineFrame {
  unsigned width{}, height{};
  // The traced layer exactly as the canvas composites it (display.hpp): linear,
  // premultiplied working-space half floats, row 0 on top.
  std::vector<DisplayPixel> pixels;
  std::shared_ptr<RenderBudget::Reservation> reservation;
  unsigned samples{};      // Samples traced (adaptive convergence may stop early).
  bool denoised{};
  std::string backend;     // "NVIDIA / OptiX, <device>" or "CPU / Embree" (ASCII: file metadata).
  std::string fallback;    // Why NVIDIA was not used (empty when it was, or not requested).
  std::string environment_error; // A missing environment lights nothing (Scheduler semantics).
  std::optional<LayerRenderIdentity> identity{};
};
// One per output job (stills, image sequences and video frames of one worker run):
// backends, meshes and decoded environments are retained between frames, so only what
// changed is rebuilt; every frame still restarts accumulation from sample 0. Once the
// NVIDIA backend failed, later frames use the CPU backend (no retry per frame).
class OfflineRenderer {
public:
  OfflineRenderer();
  [[nodiscard]] std::shared_ptr<RenderBudget> budget() const;
  ~OfflineRenderer();
  OfflineRenderer(const OfflineRenderer&) = delete;
  OfflineRenderer& operator=(const OfflineRenderer&) = delete;
  // Throws on invalid requests, backend failures (after the CPU fallback) and
  // cancellation ("Render cancelled").
  [[nodiscard]] OfflineFrame render(SolidFrameInput, const OfflineOptions& = {}, std::stop_token = {});
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
