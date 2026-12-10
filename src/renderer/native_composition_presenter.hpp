#pragma once
#include <cstdint>
#include "linux/linux_composition_presenter.hpp"

// Linux and Windows both present through the Vulkan presenter; only the native
// canvas form (X11 window, Wayland surface or HWND) differs.
namespace vecto::renderer {
using NativeCompositionPresenter = linux_platform::LinuxCompositionPresenter;
using NativeCanvasTarget = linux_platform::LinuxNativeCanvas;
inline std::uintptr_t native_canvas_handle(std::uintptr_t handle) noexcept { return handle; }
}
