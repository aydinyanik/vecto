#include "external_handle.hpp"

#include <stdexcept>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace vecto::solid {

int duplicate_external_handle(int handle, const char* what) {
  if (handle < 0) throw std::runtime_error(what);
#if defined(_WIN32)
  HANDLE copy{};
  const HANDLE process = GetCurrentProcess();
  if (!DuplicateHandle(process, LongToHandle(handle), process, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS))
    throw std::runtime_error(what);
  return HandleToLong(copy);
#else
  const int copy = dup(handle);
  if (copy < 0) throw std::runtime_error(what);
  return copy;
#endif
}

void close_external_handle(int handle) noexcept {
  if (handle < 0) return;
#if defined(_WIN32)
  CloseHandle(LongToHandle(handle));
#else
  close(handle);
#endif
}

void describe_external_memory(CUDA_EXTERNAL_MEMORY_HANDLE_DESC& description, int handle) noexcept {
#if defined(_WIN32)
  description.type = CU_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32;
  description.handle.win32.handle = LongToHandle(handle);
  description.handle.win32.name = nullptr;
#else
  description.type = CU_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD;
  description.handle.fd = handle;
#endif
}

void describe_external_semaphore(CUDA_EXTERNAL_SEMAPHORE_HANDLE_DESC& description, int handle) noexcept {
#if defined(_WIN32)
  description.type = CU_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32;
  description.handle.win32.handle = LongToHandle(handle);
  description.handle.win32.name = nullptr;
#else
  description.type = CU_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD;
  description.handle.fd = handle;
#endif
}

void release_imported_handle(int& handle) noexcept {
#if defined(_WIN32)
  close_external_handle(handle);
#endif
  handle = -1;
}
}
