#pragma once
#include <pipewire/pipewire.h>

namespace vecto::application {
// PipeWire is loaded on first use instead of linked, so Vecto still starts on
// systems without it (AppImage catalog, minimal installs). Only portal screen
// recording needs it; a missing library becomes a recording error.
struct PipeWireApi final {
  decltype(&::pw_init) init{};
  decltype(&::pw_deinit) deinit{};
  decltype(&::pw_thread_loop_new) thread_loop_new{};
  decltype(&::pw_thread_loop_destroy) thread_loop_destroy{};
  decltype(&::pw_thread_loop_get_loop) thread_loop_get_loop{};
  decltype(&::pw_thread_loop_start) thread_loop_start{};
  decltype(&::pw_thread_loop_stop) thread_loop_stop{};
  decltype(&::pw_thread_loop_lock) thread_loop_lock{};
  decltype(&::pw_thread_loop_unlock) thread_loop_unlock{};
  decltype(&::pw_context_new) context_new{};
  decltype(&::pw_context_destroy) context_destroy{};
  decltype(&::pw_context_connect_fd) context_connect_fd{};
  decltype(&::pw_core_disconnect) core_disconnect{};
  decltype(&::pw_proxy_destroy) proxy_destroy{};
  decltype(&::pw_properties_new_dict) properties_new_dict{};
  decltype(&::pw_properties_set) properties_set{};
  decltype(&::pw_stream_new) stream_new{};
  decltype(&::pw_stream_destroy) stream_destroy{};
  decltype(&::pw_stream_add_listener) stream_add_listener{};
  decltype(&::pw_stream_connect) stream_connect{};
  decltype(&::pw_stream_disconnect) stream_disconnect{};
  decltype(&::pw_stream_dequeue_buffer) stream_dequeue_buffer{};
  decltype(&::pw_stream_queue_buffer) stream_queue_buffer{};
  decltype(&::pw_stream_update_params) stream_update_params{};
};

// Loads libpipewire-0.3.so.0 once; throws std::runtime_error when unavailable.
const PipeWireApi& pipewire_api();
}
