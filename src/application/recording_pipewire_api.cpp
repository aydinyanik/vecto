#include "recording_pipewire_api.hpp"
#include <dlfcn.h>
#include <stdexcept>
#include <string>

namespace vecto::application {
namespace {
template <class Function>
void resolve(void* library, const char* name, Function& target) {
  target = reinterpret_cast<Function>(dlsym(library, name));
  if (!target)
    throw std::runtime_error(std::string("PipeWire is missing ") + name);
}

PipeWireApi load() {
  void* library = dlopen("libpipewire-0.3.so.0", RTLD_NOW | RTLD_LOCAL);
  if (!library)
    throw std::runtime_error(
        "Screen recording needs PipeWire (libpipewire-0.3.so.0), which is not installed");
  // The library stays loaded for the process lifetime.
  PipeWireApi api;
  resolve(library, "pw_init", api.init);
  resolve(library, "pw_deinit", api.deinit);
  resolve(library, "pw_thread_loop_new", api.thread_loop_new);
  resolve(library, "pw_thread_loop_destroy", api.thread_loop_destroy);
  resolve(library, "pw_thread_loop_get_loop", api.thread_loop_get_loop);
  resolve(library, "pw_thread_loop_start", api.thread_loop_start);
  resolve(library, "pw_thread_loop_stop", api.thread_loop_stop);
  resolve(library, "pw_thread_loop_lock", api.thread_loop_lock);
  resolve(library, "pw_thread_loop_unlock", api.thread_loop_unlock);
  resolve(library, "pw_context_new", api.context_new);
  resolve(library, "pw_context_destroy", api.context_destroy);
  resolve(library, "pw_context_connect_fd", api.context_connect_fd);
  resolve(library, "pw_core_disconnect", api.core_disconnect);
  resolve(library, "pw_proxy_destroy", api.proxy_destroy);
  resolve(library, "pw_properties_new_dict", api.properties_new_dict);
  resolve(library, "pw_properties_set", api.properties_set);
  resolve(library, "pw_stream_new", api.stream_new);
  resolve(library, "pw_stream_destroy", api.stream_destroy);
  resolve(library, "pw_stream_add_listener", api.stream_add_listener);
  resolve(library, "pw_stream_connect", api.stream_connect);
  resolve(library, "pw_stream_disconnect", api.stream_disconnect);
  resolve(library, "pw_stream_dequeue_buffer", api.stream_dequeue_buffer);
  resolve(library, "pw_stream_queue_buffer", api.stream_queue_buffer);
  resolve(library, "pw_stream_update_params", api.stream_update_params);
  return api;
}
}

const PipeWireApi& pipewire_api() {
  // A failed load throws out of the initializer and is retried next time.
  static const PipeWireApi api = load();
  return api;
}
}
