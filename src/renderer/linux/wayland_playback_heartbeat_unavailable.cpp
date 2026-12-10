// Windows build of the Wayland playback heartbeat: none is needed. The heartbeat
// works around a KWin compositor that idles between a canvas's commits and then
// shows them 3-5 refreshes apart. DWM composes every refresh while any window has
// a pending present, so a MAILBOX canvas frame is shown at the next vblank after
// its present (playback is paced by the timeline's precise timer and the
// presenter's slot wait). A vblank thread would add work without changing what
// DWM shows, and nothing here may delay input.
#include "wayland_playback_heartbeat.hpp"

namespace vecto::renderer::linux_platform {

struct WaylandPlaybackHeartbeat::State {};

std::unique_ptr<WaylandPlaybackHeartbeat> WaylandPlaybackHeartbeat::create(wl_display*, wl_surface*) {
  return {};
}

WaylandPlaybackHeartbeat::WaylandPlaybackHeartbeat(std::unique_ptr<State> state) : state_(std::move(state)) {}
WaylandPlaybackHeartbeat::~WaylandPlaybackHeartbeat() = default;

void WaylandPlaybackHeartbeat::set_running(bool) noexcept {}

}  // namespace vecto::renderer::linux_platform
