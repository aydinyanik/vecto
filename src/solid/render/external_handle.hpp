#pragma once
// Vulkan external memory and semaphore handles shared with the NVIDIA renderer. Linux
// exports opaque file descriptors. Windows exports opaque NT handles, carried in the
// same int fields as their 32-bit value: Windows kernel handles always fit 32 bits
// (HandleToLong/LongToHandle). -1 means no handle on both.
#include <cuda.h>

namespace vecto::solid {
// A duplicate the caller owns. Throws std::runtime_error(`what`) when unavailable.
[[nodiscard]] int duplicate_external_handle(int handle, const char* what);
void close_external_handle(int handle) noexcept;
// Sets the descriptor's type and handle for importing `handle`.
void describe_external_memory(CUDA_EXTERNAL_MEMORY_HANDLE_DESC& description, int handle) noexcept;
void describe_external_semaphore(CUDA_EXTERNAL_SEMAPHORE_HANDLE_DESC& description, int handle) noexcept;
// After a successful import: CUDA owns an imported file descriptor, while an NT handle
// stays with the caller and is closed here. Sets `handle` to -1.
void release_imported_handle(int& handle) noexcept;
}
