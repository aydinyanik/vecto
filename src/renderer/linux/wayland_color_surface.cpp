#include "wayland_color_surface.hpp"
#include "color-management-v1-client-protocol.h"
#include <wayland-client.h>
#include <unistd.h>
#include <cstring>

namespace vecto::renderer::linux_platform {
namespace {
constexpr std::uint32_t feature_bit(std::uint32_t feature) { return 1U << feature; }
}

struct WaylandColorSurface::State {
  wl_display* display{};
  wl_event_queue* queue{};
  wl_registry* registry{};
  wl_surface* target{};
  wp_color_manager_v1* manager{};
  wp_color_management_surface_v1* surface{};
  wp_color_management_surface_feedback_v1* feedback{};
  wp_image_description_v1* scrgb{};
  wp_image_description_v1* preferred_description{};
  wp_image_description_info_v1* info{};
  std::uint32_t features{}, transfers{}, primaries{}, intents{};
  bool manager_done{}, scrgb_ready{}, scrgb_failed{}, tagged{};
  bool changed{}, refresh{};
  WaylandPreferredDescription preferred, pending;

  ~State() {
    if (info) wp_image_description_info_v1_destroy(info);
    if (preferred_description) wp_image_description_v1_destroy(preferred_description);
    if (scrgb) wp_image_description_v1_destroy(scrgb);
    if (feedback) wp_color_management_surface_feedback_v1_destroy(feedback);
    if (surface) wp_color_management_surface_v1_destroy(surface);
    if (manager) wp_color_manager_v1_destroy(manager);
    if (registry) wl_registry_destroy(registry);
    if (queue) wl_event_queue_destroy(queue);
  }
  void request_preferred();
};

namespace {
using State = WaylandColorSurface::State;

void global(void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t) {
  auto& state = *static_cast<State*>(data);
  if (!state.manager && std::strcmp(interface, wp_color_manager_v1_interface.name) == 0)
    state.manager = static_cast<wp_color_manager_v1*>(
        wl_registry_bind(registry, name, &wp_color_manager_v1_interface, 1));
}
void global_remove(void*, wl_registry*, std::uint32_t) {}
const wl_registry_listener registry_listener{global, global_remove};

void supported_intent(void* data, wp_color_manager_v1*, std::uint32_t v) {
  static_cast<State*>(data)->intents |= feature_bit(v);
}
void supported_feature(void* data, wp_color_manager_v1*, std::uint32_t v) {
  static_cast<State*>(data)->features |= feature_bit(v);
}
void supported_tf(void* data, wp_color_manager_v1*, std::uint32_t v) {
  static_cast<State*>(data)->transfers |= feature_bit(v);
}
void supported_primaries(void* data, wp_color_manager_v1*, std::uint32_t v) {
  static_cast<State*>(data)->primaries |= feature_bit(v);
}
void manager_done(void* data, wp_color_manager_v1*) { static_cast<State*>(data)->manager_done = true; }
const wp_color_manager_v1_listener manager_listener{
    supported_intent, supported_feature, supported_tf, supported_primaries, manager_done};

void scrgb_failed(void* data, wp_image_description_v1*, std::uint32_t, const char*) {
  static_cast<State*>(data)->scrgb_failed = true;
}
void scrgb_ready(void* data, wp_image_description_v1*, std::uint32_t) {
  static_cast<State*>(data)->scrgb_ready = true;
}
const wp_image_description_v1_listener scrgb_listener{scrgb_failed, scrgb_ready};

void info_done(void* data, wp_image_description_info_v1* info) {
  auto& state = *static_cast<State*>(data);
  wp_image_description_info_v1_destroy(info);
  state.info = nullptr;
  state.pending.known = true;
  const auto& a = state.pending; const auto& b = state.preferred;
  state.changed = state.changed || !b.known || a.transfer != b.transfer || a.max_nits != b.max_nits ||
      a.reference_nits != b.reference_nits || a.target_max_nits != b.target_max_nits || a.min_nits != b.min_nits;
  state.preferred = state.pending;
}
void info_icc(void*, wp_image_description_info_v1*, std::int32_t fd, std::uint32_t) { if (fd >= 0) ::close(fd); }
void info_primaries(void*, wp_image_description_info_v1*, std::int32_t, std::int32_t, std::int32_t,
                    std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t) {}
void info_primaries_named(void*, wp_image_description_info_v1*, std::uint32_t) {}
void info_tf_power(void*, wp_image_description_info_v1*, std::uint32_t) {}
void info_tf_named(void* data, wp_image_description_info_v1*, std::uint32_t tf) {
  static_cast<State*>(data)->pending.transfer = tf;
}
void info_luminances(void* data, wp_image_description_info_v1*, std::uint32_t min, std::uint32_t max,
                     std::uint32_t reference) {
  auto& pending = static_cast<State*>(data)->pending;
  pending.min_nits = float(min) / 10000.0F; pending.max_nits = float(max); pending.reference_nits = float(reference);
}
void info_target_primaries(void*, wp_image_description_info_v1*, std::int32_t, std::int32_t, std::int32_t,
                           std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t) {}
void info_target_luminance(void* data, wp_image_description_info_v1*, std::uint32_t, std::uint32_t max) {
  static_cast<State*>(data)->pending.target_max_nits = float(max);
}
void info_target_max_content_light(void*, wp_image_description_info_v1*, std::uint32_t) {}
void info_target_max_frame_average(void*, wp_image_description_info_v1*, std::uint32_t) {}
const wp_image_description_info_v1_listener info_listener{
    info_done, info_icc, info_primaries, info_primaries_named, info_tf_power, info_tf_named,
    info_luminances, info_target_primaries, info_target_luminance, info_target_max_content_light, info_target_max_frame_average};

void preferred_failed(void* data, wp_image_description_v1* description, std::uint32_t, const char*) {
  auto& state = *static_cast<State*>(data);
  wp_image_description_v1_destroy(description);
  state.preferred_description = nullptr;
  state.changed = state.changed || state.preferred.known;
  state.preferred = {};
}
void preferred_ready(void* data, wp_image_description_v1* description, std::uint32_t) {
  auto& state = *static_cast<State*>(data);
  state.pending = {};
  state.info = wp_image_description_v1_get_information(description);
  wp_image_description_info_v1_add_listener(state.info, &info_listener, &state);
  wp_image_description_v1_destroy(description);
  state.preferred_description = nullptr;
}
const wp_image_description_v1_listener preferred_listener{preferred_failed, preferred_ready};

void preferred_changed(void* data, wp_color_management_surface_feedback_v1*, std::uint32_t) {
  static_cast<State*>(data)->refresh = true;
}
const wp_color_management_surface_feedback_v1_listener feedback_listener{preferred_changed};
}  // namespace

void WaylandColorSurface::State::request_preferred() {
  refresh = false;
  if (preferred_description) wp_image_description_v1_destroy(preferred_description);
  if (info) { wp_image_description_info_v1_destroy(info); info = nullptr; }
  preferred_description = wp_color_management_surface_feedback_v1_get_preferred(feedback);
  wp_image_description_v1_add_listener(preferred_description, &preferred_listener, this);
}

std::unique_ptr<WaylandColorSurface> WaylandColorSurface::create(
    const LinuxNativeCanvas& canvas, std::string& reason) {
  auto* display = static_cast<wl_display*>(canvas.wayland_display);
  auto* surface = static_cast<wl_surface*>(canvas.wayland_surface);
  auto state = std::make_unique<State>();
  state->display = display;
  state->queue = wl_display_create_queue(display);
  auto* wrapper = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
  wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapper), state->queue);
  state->registry = wl_display_get_registry(wrapper);
  wl_proxy_wrapper_destroy(wrapper);
  wl_registry_add_listener(state->registry, &registry_listener, state.get());
  if (wl_display_roundtrip_queue(display, state->queue) < 0) { reason = "Wayland connection failed"; return {}; }
  if (!state->manager) { reason = "The compositor does not support Wayland color management"; return {}; }
  wp_color_manager_v1_add_listener(state->manager, &manager_listener, state.get());
  if (wl_display_roundtrip_queue(display, state->queue) < 0 || !state->manager_done) {
    reason = "Wayland color management did not report its features"; return {};
  }
  using M = std::uint32_t;
  const bool windows_scrgb = state->features & feature_bit(M(WP_COLOR_MANAGER_V1_FEATURE_WINDOWS_SCRGB));
  const bool parametric = (state->features & feature_bit(M(WP_COLOR_MANAGER_V1_FEATURE_PARAMETRIC))) &&
      (state->features & feature_bit(M(WP_COLOR_MANAGER_V1_FEATURE_SET_LUMINANCES))) &&
      (state->transfers & feature_bit(M(WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_EXT_LINEAR))) &&
      (state->primaries & feature_bit(M(WP_COLOR_MANAGER_V1_PRIMARIES_SRGB)));
  if (!(state->intents & feature_bit(M(WP_COLOR_MANAGER_V1_RENDER_INTENT_PERCEPTUAL))) || (!windows_scrgb && !parametric)) {
    reason = "The compositor cannot describe scRGB surfaces"; return {};
  }
  if (windows_scrgb) {
    state->scrgb = wp_color_manager_v1_create_windows_scrgb(state->manager);
  } else {
    // The same encoding stated explicitly: 1.0 = 80 cd/m², reference white 203 cd/m².
    auto* creator = wp_color_manager_v1_create_parametric_creator(state->manager);
    wp_image_description_creator_params_v1_set_tf_named(creator, WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_EXT_LINEAR);
    wp_image_description_creator_params_v1_set_primaries_named(creator, WP_COLOR_MANAGER_V1_PRIMARIES_SRGB);
    wp_image_description_creator_params_v1_set_luminances(creator, 0, 80, 203);
    state->scrgb = wp_image_description_creator_params_v1_create(creator);
  }
  wp_image_description_v1_add_listener(state->scrgb, &scrgb_listener, state.get());
  state->target = surface;
  state->feedback = wp_color_manager_v1_get_surface_feedback(state->manager, surface);
  wp_color_management_surface_feedback_v1_add_listener(state->feedback, &feedback_listener, state.get());
  state->request_preferred();
  // Two round trips: the descriptions become ready, then the information arrives.
  if (wl_display_roundtrip_queue(display, state->queue) < 0 || wl_display_roundtrip_queue(display, state->queue) < 0) {
    reason = "Wayland connection failed"; return {};
  }
  if (!state->scrgb_ready || state->scrgb_failed) { reason = "The compositor rejected the scRGB description"; return {}; }
  state->changed = false;
  return std::unique_ptr<WaylandColorSurface>(new WaylandColorSurface(std::move(state)));
}

WaylandColorSurface::WaylandColorSurface(std::unique_ptr<State> state) : state_(std::move(state)) {}
WaylandColorSurface::~WaylandColorSurface() = default;

bool WaylandColorSurface::poll() {
  if (wl_display_dispatch_queue_pending(state_->display, state_->queue) < 0) return false;
  if (state_->refresh) {
    state_->request_preferred();
    wl_display_flush(state_->display);
  }
  const bool changed = state_->changed;
  state_->changed = false;
  return changed;
}

const WaylandPreferredDescription& WaylandColorSurface::preferred() const noexcept { return state_->preferred; }

bool WaylandColorSurface::set_scrgb(bool scrgb) {
  if (scrgb == state_->tagged) return true;
  // Created on first use: a WSI that tags its own swapchains needs the slot.
  if (!state_->surface) state_->surface = wp_color_manager_v1_get_surface(state_->manager, state_->target);
  if (scrgb) wp_color_management_surface_v1_set_image_description(
      state_->surface, state_->scrgb, WP_COLOR_MANAGER_V1_RENDER_INTENT_PERCEPTUAL);
  else wp_color_management_surface_v1_unset_image_description(state_->surface);
  state_->tagged = scrgb;
  return wl_display_flush(state_->display) >= 0;
}

bool WaylandColorSurface::scrgb() const noexcept { return state_->tagged; }

bool hdr_transfer(std::uint32_t transfer) noexcept {
  return transfer == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ ||
         transfer == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_HLG ||
         transfer == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_EXT_LINEAR;
}

}  // namespace vecto::renderer::linux_platform
