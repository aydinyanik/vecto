#pragma once
#include <cstdint>

namespace vecto::renderer::linux_platform {

// The native drawable a canvas presenter targets. Exactly one form is set:
// a Qt xcb (X11/XWayland) window id, a native Wayland display and surface, or
// (on Windows) the canvas HWND.
// Opaque pointers keep Xlib, libwayland and windows.h types out of shared headers.
struct LinuxNativeCanvas {
  std::uintptr_t x11_window{};
  void* wayland_display{};  // wl_display*
  void* wayland_surface{};  // wl_surface*
  void* win32_window{};     // HWND

  [[nodiscard]] bool wayland() const noexcept { return wayland_display && wayland_surface; }
  [[nodiscard]] bool win32() const noexcept { return win32_window != nullptr; }
  [[nodiscard]] bool valid() const noexcept { return wayland() || win32() || x11_window; }
};

}  // namespace vecto::renderer::linux_platform
