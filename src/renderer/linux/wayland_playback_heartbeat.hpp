#pragma once

#include <memory>

struct wl_display;
struct wl_surface;

namespace vecto::renderer::linux_platform {

// Keeps the compositor repainting every refresh while playback runs: a transparent
// 1x1 desync subsurface of the canvas (empty input region), re-committed from each
// of its frame callbacks on a private event queue and thread.
//
// With only a 60 fps canvas updating a 240 Hz output, KWin 6.3 (NVIDIA) idles
// between our frames and its composite timing wanders, so our commits were shown 3,
// 4 or 5 refreshes apart: a median 36 % of frames held exactly 4 (17-94 % per run),
// which reads like pulldown judder. Repainting every refresh made it a median 97 %
// (13 runs), with no GPU load (the GPU stayed at idle clocks) and no added latency.
class WaylandPlaybackHeartbeat final {
 public:
  // Null without wl_compositor, wl_subcompositor or wl_shm.
  [[nodiscard]] static std::unique_ptr<WaylandPlaybackHeartbeat> create(wl_display* display, wl_surface* canvas);
  ~WaylandPlaybackHeartbeat();
  WaylandPlaybackHeartbeat(const WaylandPlaybackHeartbeat&) = delete;
  WaylandPlaybackHeartbeat& operator=(const WaylandPlaybackHeartbeat&) = delete;

  void set_running(bool running) noexcept;  // UI thread

  struct State;

 private:
  explicit WaylandPlaybackHeartbeat(std::unique_ptr<State> state);
  std::unique_ptr<State> state_;
};

}  // namespace vecto::renderer::linux_platform
