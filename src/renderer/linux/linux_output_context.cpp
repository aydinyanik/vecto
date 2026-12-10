#include "linux_output_context.hpp"
#include "vecto/core/resource_budget.hpp"
#include "thickness_vulkan.hpp"
#include "linux_vulkan_context.hpp"
#include "../compositing_precision_support.hpp"
#include "../gpu_shader_cache.hpp"
#include "include/gpu/ganesh/vk/GrVkDirectContext.h"
#include "include/gpu/vk/VulkanBackendContext.h"
#include "include/gpu/vk/VulkanExtensions.h"
#include "linux_vulkan_devices.hpp"
#include "vulkan_transfer_reuse.hpp"
#include "src/gpu/GpuTypesPriv.h"
#include "src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include "solid/render/render_budget.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <vector>
#include <unordered_map>

namespace vecto::renderer {
namespace {
// One instance and device per process. Every Ganesh context leases its own
// queue: Ganesh submits without external synchronization, so contexts on
// different threads must never share a VkQueue.
struct ProcessDevice {
  VkInstance instance{};
  VkPhysicalDevice physical{};
  VkDevice device{};
  std::uint32_t family{};
  std::vector<const char*> instance_extensions, device_extensions;
  VkPhysicalDeviceFeatures features{};
  bool surface_maintenance{}, swapchain_maintenance{}, memory_budget{}, external_interop{}, present_wait{};
  linux_platform::VulkanAdapterSelection adapter;
  std::shared_ptr<solid::RenderBudget> render_budget;
  std::shared_ptr<ProcessDevice> admission_owner; // Private queue fallback keeps the shared pool discoverable.
  std::string tag;  // Device and driver identity for the persistent shader cache.
  // Read once with the device: Skia's init re-enumerates instance extensions, which
  // rescans the loader's manifests (tens of milliseconds) on every context.
  skgpu::VulkanExtensions skia_extensions;
  std::mutex mutex;
  std::vector<bool> leased;
  ~ProcessDevice() {
    if (device) vkDestroyDevice(device,nullptr);
  }
};
struct QueueLease {
  std::shared_ptr<ProcessDevice> owner;
  std::uint32_t index{};
  GrDirectContext::DirectContextID context_id;
  ~QueueLease() {
    if (!owner) return;
    if (context_id.isValid()) unregister_vulkan_devices(context_id);
    const std::scoped_lock lock(owner->mutex);
    owner->leased[index]=false;
  }
};
// Vulkan memory held through the allocators below, process-wide, and its highest
// level over the last one to two seconds. Effect passes allocate and free
// gigabytes within a frame, between the driver's once-a-second usage readings.
class AllocationLevel final {
 public:
  static AllocationLevel& shared() { static AllocationLevel level; return level; }
  void add(std::int64_t bytes) {
    const std::scoped_lock lock(mutex_);
    roll(); live_ += bytes; current_peak_ = std::max(current_peak_, live_);
  }
  VulkanAllocationLevel read() {
    const std::scoped_lock lock(mutex_);
    roll();
    return {static_cast<std::uint64_t>(std::max<std::int64_t>(0, live_)),
            static_cast<std::uint64_t>(std::max<std::int64_t>(0, std::max(previous_peak_, current_peak_)))};
  }
 private:
  void roll() {
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = now - window_;
    if (elapsed < std::chrono::seconds(1)) return;
    previous_peak_ = elapsed < std::chrono::seconds(2) ? current_peak_ : live_;
    current_peak_ = live_; window_ = now;
  }
  std::mutex mutex_;
  std::int64_t live_{}, current_peak_{}, previous_peak_{};
  std::chrono::steady_clock::time_point window_{std::chrono::steady_clock::now()};
};
// GrVkGpu destroys all resources before releasing its allocator. The lease is
// retained by that allocator, so its queue and device outlive the Ganesh context.
// Large transfer buffers take their memory from the process transfer pool.
class OwnedAllocator final : public skgpu::VulkanMemoryAllocator {
 public:
  OwnedAllocator(std::shared_ptr<QueueLease> owner,sk_sp<skgpu::VulkanMemoryAllocator> allocator,
                 std::shared_ptr<const linux_platform::TransferDevice> transfers,
                 const core::ResourceBudget* budget)
      : owner_(std::move(owner)),allocator_(std::move(allocator)),transfers_(std::move(transfers)),
        budget_(budget ? std::optional(*budget) : std::nullopt) {}
  VkResult allocateImageMemory(VkImage image,uint32_t flags,skgpu::VulkanBackendMemory* memory) override {
    return counted(allocate_image(image,flags,memory),memory);
  }
  VkResult allocateBufferMemory(VkBuffer buffer,BufferUsage usage,uint32_t flags,skgpu::VulkanBackendMemory* memory) override {
    return counted(allocate_buffer(buffer,usage,flags,memory),memory);
  }
  void getAllocInfo(const skgpu::VulkanBackendMemory& memory,skgpu::VulkanAlloc* allocation) const override {
    if (pool().owns(memory)) pool().info(memory,allocation);
    else allocator_->getAllocInfo(memory,allocation);
  }
  VkResult mapMemory(const skgpu::VulkanBackendMemory& memory,void** data) override {
    if (!pool().owns(memory)) return allocator_->mapMemory(memory,data);
    *data=pool().map(memory);  // persistently mapped
    return *data ? VK_SUCCESS : VK_ERROR_MEMORY_MAP_FAILED;
  }
  void unmapMemory(const skgpu::VulkanBackendMemory& memory) override {
    if (!pool().owns(memory)) allocator_->unmapMemory(memory);
  }
  VkResult flushMemory(const skgpu::VulkanBackendMemory& memory,VkDeviceSize offset,VkDeviceSize size) override {
    return pool().owns(memory) ? pool().flush(memory,offset,size) : allocator_->flushMemory(memory,offset,size);
  }
  VkResult invalidateMemory(const skgpu::VulkanBackendMemory& memory,VkDeviceSize offset,VkDeviceSize size) override {
    return pool().owns(memory) ? pool().invalidate(memory,offset,size) : allocator_->invalidateMemory(memory,offset,size);
  }
  void freeMemory(const skgpu::VulkanBackendMemory& memory) override {
    if (const auto found=sizes_.find(memory); found!=sizes_.end()) {
      AllocationLevel::shared().add(-found->second);
      sizes_.erase(found);
    }
    if (pool().owns(memory)) pool().free(memory);
    else allocator_->freeMemory(memory);
    charges_.erase(memory);
  }
  std::pair<uint64_t,uint64_t> totalAllocatedAndUsedMemory() const override { return allocator_->totalAllocatedAndUsedMemory(); }
 private:
  // Host-visible transfer pool blocks are not counted: they are not device memory.
  VkResult counted(VkResult result, const skgpu::VulkanBackendMemory* memory) {
    if (result != VK_SUCCESS || pool().owns(*memory)) return result;
    skgpu::VulkanAlloc allocation{};
    allocator_->getAllocInfo(*memory, &allocation);
    const auto bytes = static_cast<std::int64_t>(allocation.fSize);
    try {
      sizes_.emplace(*memory, bytes);
    } catch (const std::bad_alloc&) {
      allocator_->freeMemory(*memory);
      charges_.erase(*memory);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    AllocationLevel::shared().add(bytes);
    return result;
  }
  VkResult allocate_image(VkImage image,uint32_t flags,skgpu::VulkanBackendMemory* memory) {
    if (budget_) {
      VkMemoryRequirements required{};
      vkGetImageMemoryRequirements(owner_->owner->device, image, &required);
      return bounded(required.size, memory, [&] {
        return allocator_->allocateImageMemory(image, flags | kDedicatedAllocation_AllocationPropertyFlag, memory);
      });
    }
    return allocator_->allocateImageMemory(image,flags,memory);
  }
  VkResult allocate_buffer(VkBuffer buffer,BufferUsage usage,uint32_t flags,skgpu::VulkanBackendMemory* memory) {
    if (budget_) {
      VkMemoryRequirements required{};
      vkGetBufferMemoryRequirements(owner_->owner->device, buffer, &required);
      return bounded(required.size, memory, [&] {
        return allocator_->allocateBufferMemory(buffer, usage, flags | kDedicatedAllocation_AllocationPropertyFlag, memory);
      });
    }
    if (linux_platform::transfer_usage(usage))
      if (const auto result=pool().allocate(transfers_,buffer,usage,flags,memory)) return *result;
    return allocator_->allocateBufferMemory(buffer,usage,flags,memory);
  }
  template<class Allocate> VkResult bounded(VkDeviceSize bytes, skgpu::VulkanBackendMemory* memory, Allocate allocate) {
    // Dedicated VMA allocations have no hidden multi-megabyte pool block. Do not
    // borrow the process transfer pool: its lifetime/ledger belongs to playback.
    try {
      auto charge = budget_->reserve(bytes, "GPU output allocation");
      const auto result = allocate();
      if (result != VK_SUCCESS) return result;
      try { charges_.emplace(*memory, std::move(charge)); }
      catch (...) { allocator_->freeMemory(*memory); throw; }
      return VK_SUCCESS;
    } catch (const core::ResourceLimit&) { return VK_ERROR_OUT_OF_DEVICE_MEMORY; }
      catch (const std::bad_alloc&) { return VK_ERROR_OUT_OF_HOST_MEMORY; }
  }
  static linux_platform::TransferMemoryPool& pool() { return linux_platform::TransferMemoryPool::shared(); }
  std::shared_ptr<QueueLease> owner_;
  sk_sp<skgpu::VulkanMemoryAllocator> allocator_;
  std::shared_ptr<const linux_platform::TransferDevice> transfers_;
  std::optional<core::ResourceBudget> budget_;
  std::unordered_map<skgpu::VulkanBackendMemory, core::ResourceBudget::Lease> charges_;
  std::unordered_map<skgpu::VulkanBackendMemory, std::int64_t> sizes_;
};
// The pool's view of a device; its blocks keep the device alive until they are freed.
std::shared_ptr<const linux_platform::TransferDevice> transfer_device(const std::shared_ptr<ProcessDevice>& owner) {
  auto device=std::make_shared<linux_platform::TransferDevice>();
  device->device=owner->device;
  vkGetPhysicalDeviceMemoryProperties(owner->physical,&device->memory);
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(owner->physical,&properties);
  device->atom=std::max<VkDeviceSize>(1,properties.limits.nonCoherentAtomSize);
  device->keeper=owner;
  return device;
}

bool has_extension(const std::vector<VkExtensionProperties>& available,const char* name) {
  return std::ranges::any_of(available,[&](const auto& extension) { return std::strcmp(extension.extensionName,name)==0; });
}

// The instance lives until process exit; devices still retire with their last
// lease. NVIDIA drivers (580.82.07) keep native handles of every destroyed
// instance: two descriptors each while an X display is set, and without one the
// GPU drops out of enumeration after 18 instances, so recreated output workers
// would leak descriptors or lose the hardware device.
struct ProcessInstance {
  VkInstance instance{};
  std::vector<const char*> extensions;
  bool surface_maintenance{};
};
const ProcessInstance* process_instance(std::string& error) {
  static std::mutex mutex;
  static const ProcessInstance* created{};  // Never destroyed (see above).
  const std::scoped_lock lock(mutex);
  if (created) return created;
  auto owner=std::make_unique<ProcessInstance>();
  std::uint32_t count{};
  std::vector<VkExtensionProperties> available;
  if (vkEnumerateInstanceExtensionProperties(nullptr,&count,nullptr)==VK_SUCCESS) {
    available.resize(count);
    if (vkEnumerateInstanceExtensionProperties(nullptr,&count,available.data())!=VK_SUCCESS) available.clear();
  }
  // Canvas windows present through X11, native Wayland or a Win32 HWND (platform
  // surface extensions named literally to keep Xlib, libwayland and windows.h out
  // of this file); output-only processes never create a surface. The color space
  // extension lets a WSI report extended linear sRGB for HDR-001.
  for (const char* name:{VK_KHR_SURFACE_EXTENSION_NAME,"VK_KHR_xlib_surface","VK_KHR_wayland_surface",
                         "VK_KHR_win32_surface",VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME})
    if (has_extension(available,name)) owner->extensions.push_back(name);
  owner->surface_maintenance=has_extension(available,VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) &&
      has_extension(available,VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
  if (owner->surface_maintenance) {
    owner->extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    owner->extensions.push_back(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
  }
  VkApplicationInfo app{};
  app.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName="Vecto"; app.apiVersion=VK_API_VERSION_1_1;
  VkInstanceCreateInfo create{};
  create.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; create.pApplicationInfo=&app;
  create.enabledExtensionCount=static_cast<std::uint32_t>(owner->extensions.size());
  create.ppEnabledExtensionNames=owner->extensions.data();
  if (vkCreateInstance(&create,nullptr,&owner->instance)!=VK_SUCCESS) { error="Create Vulkan instance failed"; return nullptr; }
  created=owner.release();
  return created;
}

PFN_vkVoidFunction vulkan_proc(const char* name,VkInstance instance,VkDevice device) {
  return device?vkGetDeviceProcAddr(device,name):vkGetInstanceProcAddr(instance,name);
}

std::shared_ptr<ProcessDevice> create_device(std::uint32_t maximum_queues,std::string& error) {
  const auto* shared_instance=process_instance(error);
  if (!shared_instance) return {};
  auto owner=std::make_shared<ProcessDevice>();
  owner->instance=shared_instance->instance;
  owner->instance_extensions=shared_instance->extensions;
  owner->surface_maintenance=shared_instance->surface_maintenance;
  std::uint32_t count{};
  std::vector<VkExtensionProperties> available;
  if (vkEnumeratePhysicalDevices(owner->instance,&count,nullptr)!=VK_SUCCESS) { error="Enumerate Vulkan devices failed"; return {}; }
  std::vector<VkPhysicalDevice> devices(count);
  if (vkEnumeratePhysicalDevices(owner->instance,&count,devices.data())!=VK_SUCCESS) { error="Read Vulkan devices failed"; return {}; }
  // Discrete hardware is preferred; a software Vulkan implementation is never a fallback.
  int best=-1; std::uint32_t queue_count{};
  VkPhysicalDeviceProperties selected{};
  for (auto candidate:devices) {
    ++owner->adapter.enumerated;
    VkPhysicalDeviceProperties properties{}; vkGetPhysicalDeviceProperties(candidate,&properties);
    if (properties.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && properties.deviceType!=VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
      ++owner->adapter.software_rejected; continue;
    }
    const int score=properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?2:1;
    if (score<=best) continue;
    std::uint32_t family_count{}; vkGetPhysicalDeviceQueueFamilyProperties(candidate,&family_count,nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(candidate,&family_count,families.data());
    for (std::uint32_t family=0;family<family_count;++family) {
      if (!(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT)) continue;
      best=score; owner->physical=candidate; owner->family=family; selected=properties;
      queue_count=std::min(families[family].queueCount,maximum_queues);
      break;
    }
  }
  if (!owner->physical) { error="No hardware Vulkan graphics device is available"; return {}; }
  owner->adapter.luid=(std::uint64_t(selected.vendorID)<<32)|selected.deviceID;
  char tag[64];
  std::snprintf(tag,sizeof(tag),"vk-%04x-%04x-%08x",selected.vendorID,selected.deviceID,selected.driverVersion);
  owner->tag=tag;
  available.clear();
  if (vkEnumerateDeviceExtensionProperties(owner->physical,nullptr,&count,nullptr)==VK_SUCCESS) {
    available.resize(count);
    if (vkEnumerateDeviceExtensionProperties(owner->physical,nullptr,&count,available.data())!=VK_SUCCESS) available.clear();
  }
  // External memory and semaphores share images with the CUDA path tracer (Vulkan 1.1
  // core provides the capability queries): opaque file descriptors on Linux, opaque NT
  // handles on Windows (named literally to keep windows.h out of this file).
#if defined(_WIN32)
  const char* const external_memory="VK_KHR_external_memory_win32";
  const char* const external_semaphore="VK_KHR_external_semaphore_win32";
#else
  const char* const external_memory=VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
  const char* const external_semaphore=VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME;
#endif
  for (const char* name:{VK_KHR_SWAPCHAIN_EXTENSION_NAME,external_memory,external_semaphore})
    if (has_extension(available,name)) owner->device_extensions.push_back(name);
  owner->external_interop=has_extension(available,external_memory) &&
      has_extension(available,external_semaphore);
  owner->memory_budget=has_extension(available,VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
  VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT maintenance{};
  maintenance.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
  if (owner->surface_maintenance && has_extension(available,VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) {
    VkPhysicalDeviceFeatures2 features{};
    features.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext=&maintenance; vkGetPhysicalDeviceFeatures2(owner->physical,&features);
    owner->swapchain_maintenance=maintenance.swapchainMaintenance1;
    if (owner->swapchain_maintenance) owner->device_extensions.push_back(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
  }
  VkPhysicalDevicePresentIdFeaturesKHR present_id{};
  present_id.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
  VkPhysicalDevicePresentWaitFeaturesKHR present_wait{};
  present_wait.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
  if (has_extension(available,VK_KHR_PRESENT_ID_EXTENSION_NAME) && has_extension(available,VK_KHR_PRESENT_WAIT_EXTENSION_NAME)) {
    VkPhysicalDeviceFeatures2 queried{};
    queried.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    queried.pNext=&present_id; present_id.pNext=&present_wait;
    vkGetPhysicalDeviceFeatures2(owner->physical,&queried);
    owner->present_wait=present_id.presentId && present_wait.presentWait;
    if (owner->present_wait) {
      owner->device_extensions.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
      owner->device_extensions.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
    }
  }
  // The first queue serves the interactive canvas context and outranks worker queues.
  std::vector<float> priorities(queue_count,0.5F); priorities[0]=1;
  VkDeviceQueueCreateInfo queue{};
  queue.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  queue.queueFamilyIndex=owner->family; queue.queueCount=queue_count; queue.pQueuePriorities=priorities.data();
  vkGetPhysicalDeviceFeatures(owner->physical,&owner->features);
  VkDeviceCreateInfo device{};
  device.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  device.queueCreateInfoCount=1; device.pQueueCreateInfos=&queue; device.pEnabledFeatures=&owner->features;
  device.enabledExtensionCount=static_cast<std::uint32_t>(owner->device_extensions.size()); device.ppEnabledExtensionNames=owner->device_extensions.data();
  if (owner->swapchain_maintenance) device.pNext=&maintenance;
  if (owner->present_wait) { present_wait.pNext=const_cast<void*>(device.pNext); device.pNext=&present_id; }
  if (vkCreateDevice(owner->physical,&device,nullptr,&owner->device)!=VK_SUCCESS) { error="Create hardware Vulkan device failed"; return {}; }
  // One admission pool for every context/queue of this device. Keep the existing
  // three-quarter policy; solids and particles must not each claim that allowance.
  VkPhysicalDeviceMemoryBudgetPropertiesEXT memory_budget{};
  memory_budget.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
  VkPhysicalDeviceMemoryProperties2 memory{};
  memory.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
  if(owner->memory_budget)memory.pNext=&memory_budget;
  vkGetPhysicalDeviceMemoryProperties2(owner->physical,&memory);
  std::size_t local_budget{};
  for(std::uint32_t i=0;i<memory.memoryProperties.memoryHeapCount;++i)
    if(memory.memoryProperties.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
      local_budget+=owner->memory_budget?memory_budget.heapBudget[i]:memory.memoryProperties.memoryHeaps[i].size;
  owner->render_budget=std::make_shared<solid::RenderBudget>(
      std::max(solid::kDefaultRenderBudget,local_budget/4*3));
  owner->leased.assign(queue_count,false);
  owner->skia_extensions.init(vulkan_proc,owner->instance,owner->physical,
      static_cast<std::uint32_t>(owner->instance_extensions.size()),owner->instance_extensions.data(),
      static_cast<std::uint32_t>(owner->device_extensions.size()),owner->device_extensions.data());
  return owner;
}

std::shared_ptr<ProcessDevice> process_device(std::string& error) {
  static std::mutex mutex;
  static std::weak_ptr<ProcessDevice> current;
  const std::scoped_lock lock(mutex);
  if (auto existing=current.lock()) return existing;
  auto created=create_device(4,error);
  current=created;
  // GPU memory pressure: 3D/particle memory only grows into free space above the resume threshold.
  if (created) core::GpuMemoryPressure::instance().follow_growth([budget=std::weak_ptr(created->render_budget)](std::uint64_t growth) {
    if (const auto ledger=budget.lock()) {
      const std::uint64_t held=ledger->bytes();
      ledger->cap_total(growth>=std::uint64_t(SIZE_MAX)-held ? SIZE_MAX : std::size_t(held+growth));
    }
  });
  return created;
}

struct LeasedContext {
  sk_sp<GrDirectContext> context;
  VkQueue queue{};
};
// Null when every queue of the device is leased.
LeasedContext make_context(const std::shared_ptr<ProcessDevice>& owner,bool interactive,std::size_t cache_limit,
                          const core::ResourceBudget* budget=nullptr) {
  auto lease=std::make_shared<QueueLease>();
  {
    const std::scoped_lock lock(owner->mutex);
    const auto size=owner->leased.size();
    std::optional<std::uint32_t> index;
    if (interactive && !owner->leased[0]) index=0;
    for (auto i=size;!index && i-->0;) if (!owner->leased[i]) index=std::uint32_t(i);
    if (!index) return {};
    owner->leased[*index]=true;
    lease->owner=owner; lease->index=*index;
  }
  skgpu::VulkanBackendContext backend;
  backend.fInstance=owner->instance; backend.fPhysicalDevice=owner->physical; backend.fDevice=owner->device;
  vkGetDeviceQueue(owner->device,owner->family,lease->index,&backend.fQueue);
  backend.fGraphicsQueueIndex=owner->family; backend.fMaxAPIVersion=VK_API_VERSION_1_1;
  backend.fDeviceFeatures=&owner->features;
  backend.fGetProc=vulkan_proc;
  backend.fVkExtensions=&owner->skia_extensions;
  auto allocator=make_vulkan_memory_allocator(backend);
  if (!allocator) return {};
  backend.fMemoryAllocator=sk_make_sp<OwnedAllocator>(lease,std::move(allocator),transfer_device(owner),budget);
  auto options=ganesh_context_options(owner->tag);
  // Every staging buffer at least the transfer pool's size, so all uploads take its kept blocks.
  // Smaller ones (Skia's minimum is 64 KiB; a paint tile write is about 530 KiB) went to VMA, which
  // took a new 4 MiB host block for them. On Windows that is the uncached type at 28 ms per MiB:
  // a playback fill that uploaded a large Paint Layer froze the UI thread for 1-3 s.
  options.fMinimumStagingBufferSize=linux_platform::kTransferReuseBytes;
  auto context=GrDirectContexts::MakeVulkan(backend,options);
  if (!context) return {};
  context->setResourceCacheLimit(budget ? std::min(cache_limit, budget->usage().limit / 4) : cache_limit);
  register_vulkan_devices(*context,{owner->physical,owner->device,backend.fQueue,owner->family,owner->render_budget});
  lease->context_id=context->directContextID();
  return {std::move(context),backend.fQueue};
}
}  // namespace

namespace {
std::atomic<const void*> canvas_device{};

// Keeps a prepared device alive until the canvas context takes it over:
// process_device() only remembers devices weakly. Never destroyed, like the
// process instance.
struct PreparedDevice {
  std::mutex mutex;
  std::shared_ptr<ProcessDevice> device;
  bool claimed{};
};
PreparedDevice& prepared_device() {
  static auto* prepared = new PreparedDevice;
  return *prepared;
}
}  // namespace

std::jthread prepare_canvas_gpu_device() {
  return std::jthread([] {
    std::string error;
    auto device = process_device(error);
    auto& prepared = prepared_device();
    const std::scoped_lock lock(prepared.mutex);
    if (!prepared.claimed) prepared.device = std::move(device);
  });
}
sk_sp<skgpu::VulkanMemoryAllocator> make_vulkan_memory_allocator(const skgpu::VulkanBackendContext& backend) {
  return skgpu::VulkanMemoryAllocators::Make(backend,skgpu::ThreadSafe::kNo);
}

const void* gpu_device_of(const GrDirectContext& context) {
  const auto devices=find_vulkan_devices(context);
  return devices ? static_cast<const void*>(devices->device) : nullptr;
}

const void* canvas_gpu_device() { return canvas_device.load(); }

VulkanAllocationLevel vulkan_allocation_level() { return AllocationLevel::shared().read(); }
sk_sp<GrDirectContext> make_output_context(std::size_t preferred_small_heap_bytes, const core::ResourceBudget* budget) {
  // Vulkan's pinned allocator owns its pooling policy; the Windows diagnostic
  // heap-size override has no equivalent Vulkan allocation setting.
  (void)preferred_small_heap_bytes;
  constexpr std::size_t cache_limit=512ULL*1024*1024;
  std::string error;
  const auto shared=process_device(error);
  if (shared)
    if (auto leased=make_context(shared,false,cache_limit,budget); leased.context) return leased.context;
  // A private logical device on the same physical GPU must share admission too.
  if (auto owner=create_device(1,error)) {
    if(shared && owner->physical==shared->physical) {
      owner->render_budget=shared->render_budget;owner->admission_owner=shared;
    }
    return make_context(owner,false,cache_limit,budget).context;
  }
  return {};
}

namespace linux_platform {
std::optional<OffscreenVulkanQueue> lease_offscreen_queue(std::string& error) {
  error.clear();
  auto owner=process_device(error);
  if (!owner) return std::nullopt;
  auto lease=std::make_shared<QueueLease>();
  {
    const std::scoped_lock lock(owner->mutex);
    std::optional<std::uint32_t> index;
    for (auto i=owner->leased.size();i-->1;) if (!owner->leased[i]) { index=std::uint32_t(i); break; }
    if (!index) { error="No exclusive offscreen Vulkan queue is available"; return std::nullopt; }
    owner->leased[*index]=true; lease->owner=owner; lease->index=*index;
  }
  OffscreenVulkanQueue result;
  result.instance=owner->instance; result.physical=owner->physical; result.device=owner->device;
  result.family=owner->family; result.index=lease->index; result.enabled_features=owner->features;
  vkGetDeviceQueue(owner->device,owner->family,lease->index,&result.queue);
  result.lease=std::move(lease);
  return result;
}
SharedVulkanContext::~SharedVulkanContext() {
  if (!context) return;
  caches.clear();
  store_pipeline_cache();
  (void)gpu_shader_cache().save();
  context->releaseResourcesAndAbandonContext();
}

void SharedVulkanContext::store_pipeline_cache() {
  if (context && !context->abandoned() && context->hasNewVkPipelineCacheData()) context->storeVkPipelineCacheData();
}

std::shared_ptr<SharedVulkanContext> shared_canvas_context(std::string& error) {
  static std::weak_ptr<SharedVulkanContext> current;
  if (auto existing=current.lock()) return existing;
  // Ganesh frees a scratch texture the moment it is released while the cache is over this limit, and
  // creates it again for the next frame. A 4K canvas filled 252 of 256 MiB before anything was drawn; from
  // then on each frame created the offscreen layers it draws through anew, 86 ms a frame while a stroke
  // painted over existing pixels. The limit only bounds what is kept for reuse.
  constexpr std::size_t cache_limit=1024U*1024U*1024U;
  auto owner=process_device(error);
  {
    auto& prepared = prepared_device();
    const std::scoped_lock lock(prepared.mutex);
    prepared.claimed = true;
    prepared.device.reset();
  }
  if (!owner) return {};
  auto leased=make_context(owner,true,cache_limit);
  if (!leased.context) {
    // Worker contexts hold every shared queue: present from a private device.
    const auto shared_owner=owner;
    owner=create_device(1,error);
    if (!owner) return {};
    if(owner->physical==shared_owner->physical) {
      owner->render_budget=shared_owner->render_budget;owner->admission_owner=shared_owner;
    }
    leased=make_context(owner,true,cache_limit);
  }
  if (!leased.context) { error="Skia Ganesh failed to initialize its Vulkan context"; return {}; }
  auto shared=std::make_shared<SharedVulkanContext>();
  shared->instance=owner->instance; shared->physical=owner->physical; shared->device=owner->device;
  shared->queue=leased.queue; shared->family=owner->family;
  shared->present_wait=owner->present_wait; shared->surface_maintenance=owner->surface_maintenance; shared->swapchain_maintenance=owner->swapchain_maintenance;
  shared->memory_budget=owner->memory_budget; shared->adapter=owner->adapter;
  shared->external_interop=owner->external_interop;
  shared->context=std::move(leased.context); shared->device_owner=std::move(owner);
  canvas_device.store(shared->device);
  note_canvas_full_precision(shared->context->colorTypeSupportedAsSurface(kRGBA_F32_SkColorType));
  // Thickness Fills on this context run their exact build and query as compute.
  shared->caches.get<detail::ThicknessComputeSlot>().compute=make_vulkan_thickness_compute(*shared);
  current=shared;
  return shared;
}
}  // namespace linux_platform
}  // namespace vecto::renderer
