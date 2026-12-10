#include "dynamic_library.hpp"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace vecto::solid {
namespace {
#if defined(_WIN32)
std::string last_error_text() {
  const DWORD code = GetLastError();
  char* text = nullptr;
  const DWORD length = FormatMessageA(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, 0, reinterpret_cast<char*>(&text), 0, nullptr);
  std::string result = length && text ? std::string(text, length) : "error " + std::to_string(code);
  if (text) LocalFree(text);
  while (!result.empty() && (result.back() == '\n' || result.back() == '\r' || result.back() == ' '))
    result.pop_back();
  return result;
}
#endif
}

void* open_dynamic_library(const std::filesystem::path& path, bool pinned, std::string& error) {
#if defined(_WIN32)
  const auto module = LoadLibraryExW(path.c_str(), nullptr,
      LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (!module) {
    error = path.string() + ": " + last_error_text();
    return nullptr;
  }
  if (pinned) {
    HMODULE pinned_module{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
        reinterpret_cast<LPCWSTR>(module), &pinned_module);
  }
  return reinterpret_cast<void*>(module);
#else
  void* library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL | (pinned ? RTLD_NODELETE : 0));
  if (!library) error = dlerror();
  return library;
#endif
}

void* open_cuda_driver_library(std::string& error) {
#if defined(_WIN32)
  const auto module = LoadLibraryExW(L"nvcuda.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!module) {
    error = "nvcuda.dll: " + last_error_text();
    return nullptr;
  }
  return reinterpret_cast<void*>(module);
#else
  void* library = dlopen("libcuda.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!library) error = dlerror();
  return library;
#endif
}

void* dynamic_library_symbol(void* library, const char* name) noexcept {
#if defined(_WIN32)
  return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name));
#else
  return dlsym(library, name);
#endif
}

void close_dynamic_library(void* library) noexcept {
  if (!library) return;
#if defined(_WIN32)
  FreeLibrary(static_cast<HMODULE>(library));
#else
  dlclose(library);
#endif
}
}
