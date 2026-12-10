#pragma once
// Interaction trace: a timestamped log of what happens between input and the picture on screen.
//
// Set VECTO_INTERACTION_TRACE to a file path before starting Vecto; without it every call is one
// branch on a cached flag. Each line is
//   <milliseconds on the steady clock> <thread id> <EVENT> key=value ...
// Events (see docs/workflows/interaction-trace.md for how to read them):
//   PRESS / RELEASE      canvas mouse button, with the canvas position
//   QUALITY_REQUEST      a request to evaluate at another quality, and its result
//   SUBMIT               the canvas hands an evaluated scene to the presenter
//   FRAME / GPU_DONE     a canvas frame recorded (CPU time) and its GPU work finished
//   DEFER                a canvas frame postponed, with the reason
//   RASTER               an effect raster rendered (cache miss), with size, quality and CPU time
//   FILL                 one playback-cache fill unit drawn on the UI thread
//   UI_STALL             one UI-thread event that took 30 ms or more, with its receiver
// Lines from different threads interleave; the timestamps order them.

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace vecto::core {

namespace interaction_trace_detail {

struct Sink {
  std::FILE* file{};
  std::mutex mutex;

  Sink() {
#if defined(_WIN32)
    char* path{};
    std::size_t size{};
    if (_dupenv_s(&path, &size, "VECTO_INTERACTION_TRACE") == 0 && path) {
      if (*path) fopen_s(&file, path, "w");
      std::free(path);
    }
#else
    if (const char* path = std::getenv("VECTO_INTERACTION_TRACE"); path && *path) file = std::fopen(path, "w");
#endif
  }
};

inline Sink& sink() {
  static auto* value = new Sink;  // never destroyed: worker threads may trace during exit
  return *value;
}

}  // namespace interaction_trace_detail

[[nodiscard]] inline bool interaction_trace_enabled() {
  static const bool enabled = interaction_trace_detail::sink().file != nullptr;
  return enabled;
}

// Milliseconds on the steady clock, the timestamp of every trace line.
[[nodiscard]] inline double interaction_trace_now() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// One line: `event` then printf-style fields. Flushed at once, so a freeze still leaves its lines.
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
inline void interaction_trace(const char* event, const char* format = "", ...) {
  if (!interaction_trace_enabled()) return;
  auto& sink = interaction_trace_detail::sink();
  const auto now = interaction_trace_now();
  const auto thread = std::hash<std::thread::id>{}(std::this_thread::get_id()) % 100000;
  const std::scoped_lock lock(sink.mutex);
  std::fprintf(sink.file, "%.2f %05zu %s ", now, thread, event);
  va_list arguments;
  va_start(arguments, format);
  std::vfprintf(sink.file, format, arguments);
  va_end(arguments);
  std::fputc('\n', sink.file);
  std::fflush(sink.file);
}

}  // namespace vecto::core
