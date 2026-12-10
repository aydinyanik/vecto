#pragma once
// Imports the UI device's exported memory and semaphores into the private Filament
// device. Linux shares opaque file descriptors. Windows shares opaque NT handles,
// carried in the same int fields as their 32-bit value (see
// src/solid/render/external_handle.hpp). -1 means no handle on both.
#include "vulkan_resources.hpp"
#include <vector>

namespace vecto::renderer::gltf {
extern const VkExternalMemoryHandleTypeFlagBits external_memory_type;
extern const VkExternalSemaphoreHandleTypeFlagBits external_semaphore_type;

// Adds the device extensions the imports need to `extensions`, without duplicates.
void add_external_import_extensions(std::vector<const char*>& extensions);

// A duplicate the caller owns; throws with `what` when the handle cannot be duplicated.
[[nodiscard]] int duplicate_external(int handle, const char* what);
void close_external(int handle) noexcept;

// Both imports take over `handle`, whatever they return: the device owns an imported
// file descriptor, while an NT handle (and any handle of a failed import) is closed.
// `allocation.pNext` is chained behind the import structure.
[[nodiscard]] VkResult import_external_memory(VkDevice device, VkMemoryAllocateInfo allocation,
                                              int handle, VkDeviceMemory& memory);
[[nodiscard]] VkResult import_external_semaphore(VkDevice device, VkSemaphore semaphore, int handle);
} // namespace vecto::renderer::gltf
