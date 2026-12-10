#pragma once
#include <X11/Xlib.h>
#include <atomic>
#include <mutex>

namespace vecto::application {
inline std::mutex x_error_mutex;
inline std::atomic<Display*> guarded_display{};
inline std::atomic<int> x_error{};
inline std::atomic<XErrorHandler> previous_handler{};
inline int capture_error(Display* display, XErrorEvent* error) {
  if (display == guarded_display) { x_error = error->error_code; return 0; }
  const auto previous = previous_handler.load();
  return previous ? previous(display, error) : 0;
}
struct Guard final {
  std::unique_lock<std::mutex> lock{x_error_mutex};
  explicit Guard(Display* display) {
    guarded_display = display; x_error = 0; previous_handler = XSetErrorHandler(capture_error);
  }
  bool ok() { XSync(guarded_display, False); return x_error == 0; }
  ~Guard() { XSync(guarded_display, False); XSetErrorHandler(previous_handler); guarded_display = nullptr; }
};
} // namespace vecto::application
