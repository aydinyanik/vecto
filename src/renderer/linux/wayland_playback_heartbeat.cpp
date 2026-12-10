#include "wayland_playback_heartbeat.hpp"
#include <wayland-client.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <unistd.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>

namespace vecto::renderer::linux_platform {

struct WaylandPlaybackHeartbeat::State {
  wl_display* display{};
  wl_event_queue* queue{};
  wl_registry* registry{};
  wl_surface* canvas{};
  wl_compositor* compositor{};
  wl_subcompositor* subcompositor{};
  wl_shm* shm{};
  wl_surface* heart{};
  wl_subsurface* subsurface{};
  wl_buffer* buffer{};
  wl_callback* frame{};
  bool running{};
  // Frame callbacks are dispatched on `dispatcher` as they arrive, so each beat
  // follows the previous refresh without waiting for the UI thread.
  std::mutex lock;
  std::thread dispatcher;
  int wake{-1};
  std::atomic<bool> stopping{};

  ~State() {
    if (dispatcher.joinable()) {
      stopping = true;
      signal();
      dispatcher.join();
    }
    if (wake >= 0) close(wake);
    if (frame) wl_callback_destroy(frame);
    if (subsurface) wl_subsurface_destroy(subsurface);
    if (heart) wl_surface_destroy(heart);
    if (buffer) wl_buffer_destroy(buffer);
    if (shm) wl_shm_destroy(shm);
    if (subcompositor) wl_subcompositor_destroy(subcompositor);
    if (compositor) wl_compositor_destroy(compositor);
    if (registry) wl_registry_destroy(registry);
    if (queue) wl_event_queue_destroy(queue);
  }
  void signal() const {
    const std::uint64_t one = 1;
    (void)!write(wake, &one, sizeof(one));
  }
  bool create_heart();
  void beat();
  // Reads alongside Qt's event thread (wl_display_prepare_read protocol): both
  // wake on the socket, the last reader reads, each dispatches its own queue.
  void dispatch() {
    while (!stopping) {
      {
        const std::lock_guard guard(lock);
        while (wl_display_prepare_read_queue(display, queue) != 0)
          if (wl_display_dispatch_queue_pending(display, queue) < 0) return;
      }
      wl_display_flush(display);
      pollfd fds[2]{{wl_display_get_fd(display), POLLIN, 0}, {wake, POLLIN, 0}};
      if (poll(fds, 2, 250) > 0 && (fds[0].revents & POLLIN) && !stopping) {
        if (wl_display_read_events(display) < 0) return;
      } else {
        wl_display_cancel_read(display);
        if (fds[1].revents & POLLIN) { std::uint64_t count{}; (void)!read(wake, &count, sizeof(count)); }
      }
      const std::lock_guard guard(lock);
      if (wl_display_dispatch_queue_pending(display, queue) < 0) return;
    }
  }
};

namespace {
using State = WaylandPlaybackHeartbeat::State;

void global(void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t) {
  auto& state = *static_cast<State*>(data);
  if (!state.compositor && std::strcmp(interface, wl_compositor_interface.name) == 0)
    state.compositor = static_cast<wl_compositor*>(wl_registry_bind(registry, name, &wl_compositor_interface, 4));
  else if (!state.subcompositor && std::strcmp(interface, wl_subcompositor_interface.name) == 0)
    state.subcompositor = static_cast<wl_subcompositor*>(wl_registry_bind(registry, name, &wl_subcompositor_interface, 1));
  else if (!state.shm && std::strcmp(interface, wl_shm_interface.name) == 0)
    state.shm = static_cast<wl_shm*>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
}
void global_remove(void*, wl_registry*, std::uint32_t) {}
const wl_registry_listener registry_listener{global, global_remove};

void frame_done(void* data, wl_callback* callback, std::uint32_t) {
  auto& state = *static_cast<State*>(data);
  wl_callback_destroy(callback); state.frame = nullptr;
  if (state.running) state.beat();
}
const wl_callback_listener frame_listener{frame_done};
}  // namespace

bool State::create_heart() {
  if (heart) return true;
  const int fd = memfd_create("vecto-heartbeat", MFD_CLOEXEC);
  if (fd < 0) return false;
  if (ftruncate(fd, 4) != 0) { close(fd); return false; }  // one transparent ARGB pixel (zero-filled)
  auto* pool = wl_shm_create_pool(shm, fd, 4);
  buffer = wl_shm_pool_create_buffer(pool, 0, 1, 1, 4, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool); close(fd);
  heart = wl_compositor_create_surface(compositor);
  auto* none = wl_compositor_create_region(compositor);  // never takes input
  wl_surface_set_input_region(heart, none); wl_region_destroy(none);
  subsurface = wl_subcompositor_get_subsurface(subcompositor, heart, canvas);
  wl_subsurface_set_desync(subsurface);
  return true;
}

void State::beat() {
  frame = wl_surface_frame(heart);
  wl_callback_add_listener(frame, &frame_listener, this);
  wl_surface_attach(heart, buffer, 0, 0);
  wl_surface_damage_buffer(heart, 0, 0, 1, 1);
  wl_surface_commit(heart);
}

std::unique_ptr<WaylandPlaybackHeartbeat> WaylandPlaybackHeartbeat::create(wl_display* display, wl_surface* canvas) {
  if (!display || !canvas) return {};
  auto state = std::make_unique<State>();
  state->display = display; state->canvas = canvas;
  state->queue = wl_display_create_queue(display);
  auto* wrapper = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
  wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapper), state->queue);
  state->registry = wl_display_get_registry(wrapper);
  wl_proxy_wrapper_destroy(wrapper);
  wl_registry_add_listener(state->registry, &registry_listener, state.get());
  if (wl_display_roundtrip_queue(display, state->queue) < 0 || !state->compositor || !state->subcompositor || !state->shm)
    return {};
  state->wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (state->wake < 0) return {};
  state->dispatcher = std::thread([raw = state.get()] { raw->dispatch(); });
  return std::unique_ptr<WaylandPlaybackHeartbeat>(new WaylandPlaybackHeartbeat(std::move(state)));
}

WaylandPlaybackHeartbeat::WaylandPlaybackHeartbeat(std::unique_ptr<State> state) : state_(std::move(state)) {}
WaylandPlaybackHeartbeat::~WaylandPlaybackHeartbeat() = default;

void WaylandPlaybackHeartbeat::set_running(bool running) noexcept {
  auto& state = *state_;
  const std::lock_guard guard(state.lock);
  if (state.running == running) return;
  state.running = running;
  // A beat in flight continues the chain; stopping lets its frame callback end it.
  if (running && !state.frame && state.create_heart()) state.beat();
  state.signal();  // the dispatcher flushes the requests now
}

}  // namespace vecto::renderer::linux_platform
