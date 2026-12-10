#pragma once
// Loads the path tracer's optional runtimes (NVIDIA driver, Embree, OIDN) on first use:
// dlopen on Linux, LoadLibraryExW on Windows. Keeps <dlfcn.h> and <windows.h> out of
// the renderer headers.
#include <filesystem>
#include <string>

namespace vecto::solid {
// A loaded library, or nullptr with `error` set. Windows resolves the library's own
// dependencies from its directory first (oneTBB beside Embree and OIDN).
// `pinned` keeps the code mapped until process exit, even after close_dynamic_library.
[[nodiscard]] void* open_dynamic_library(const std::filesystem::path& path, bool pinned, std::string& error);
// The NVIDIA driver API library (libcuda.so.1, nvcuda.dll) from the system location.
[[nodiscard]] void* open_cuda_driver_library(std::string& error);
[[nodiscard]] void* dynamic_library_symbol(void* library, const char* name) noexcept;
void close_dynamic_library(void* library) noexcept;
}
