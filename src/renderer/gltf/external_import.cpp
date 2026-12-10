#include "external_import.hpp"

#include <algorithm>
#include <cstring>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace vecto::renderer::gltf {
using namespace bluevk;

#if defined(_WIN32)
const VkExternalMemoryHandleTypeFlagBits external_memory_type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
const VkExternalSemaphoreHandleTypeFlagBits external_semaphore_type =
    VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#else
const VkExternalMemoryHandleTypeFlagBits external_memory_type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
const VkExternalSemaphoreHandleTypeFlagBits external_semaphore_type =
    VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
#endif

void add_external_import_extensions(std::vector<const char*>& extensions) {
#if defined(_WIN32)
  const char* const required[] = {VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
                                  VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
#else
  const char* const required[] = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
                                  VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME};
#endif
  for (const char* name : required) {
    const auto same = [name](const char* value) { return std::strcmp(value, name) == 0; };
    if (std::none_of(extensions.begin(), extensions.end(), same)) extensions.push_back(name);
  }
}

int duplicate_external(int handle, const char* what) {
  require(handle >= 0, what);
#if defined(_WIN32)
  HANDLE copy{};
  const HANDLE process = GetCurrentProcess();
  const BOOL duplicated =
      DuplicateHandle(process, LongToHandle(handle), process, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS);
  require(duplicated != FALSE, what);
  return HandleToLong(copy);
#else
  const int copy = dup(handle);
  require(copy >= 0, what);
  return copy;
#endif
}

void close_external(int handle) noexcept {
  if (handle < 0) return;
#if defined(_WIN32)
  CloseHandle(LongToHandle(handle));
#else
  (void)close(handle);
#endif
}

VkResult import_external_memory(VkDevice device, VkMemoryAllocateInfo allocation, int handle,
                                VkDeviceMemory& memory) {
#if defined(_WIN32)
  VkImportMemoryWin32HandleInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR};
  import.handle = LongToHandle(handle);
#else
  VkImportMemoryFdInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR};
  import.fd = handle;
#endif
  import.handleType = external_memory_type;
  import.pNext = allocation.pNext;
  allocation.pNext = &import;
  const VkResult result = vkAllocateMemory(device, &allocation, nullptr, &memory);
#if defined(_WIN32)
  close_external(handle);
#else
  if (result != VK_SUCCESS) close_external(handle);
#endif
  return result;
}

VkResult import_external_semaphore(VkDevice device, VkSemaphore semaphore, int handle) {
#if defined(_WIN32)
  const auto import_handle = reinterpret_cast<PFN_vkImportSemaphoreWin32HandleKHR>(
      vkGetDeviceProcAddr(device, "vkImportSemaphoreWin32HandleKHR"));
  VkImportSemaphoreWin32HandleInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR};
  import.handle = LongToHandle(handle);
#else
  const auto import_handle =
      reinterpret_cast<PFN_vkImportSemaphoreFdKHR>(vkGetDeviceProcAddr(device, "vkImportSemaphoreFdKHR"));
  VkImportSemaphoreFdInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
  import.fd = handle;
#endif
  import.semaphore = semaphore;
  import.handleType = external_semaphore_type;
  const VkResult result = import_handle ? import_handle(device, &import) : VK_ERROR_EXTENSION_NOT_PRESENT;
#if defined(_WIN32)
  close_external(handle);
#else
  if (result != VK_SUCCESS) close_external(handle);
#endif
  return result;
}
} // namespace vecto::renderer::gltf
