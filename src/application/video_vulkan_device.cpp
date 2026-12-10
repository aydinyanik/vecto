#include "video_vulkan_device.hpp"

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
#include <libavutil/log.h>
#include <libavutil/mem.h>
#include <libavutil/version.h>
}
#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace vecto::application {
namespace {
void check(VkResult result, const char* operation) {
  if (result != VK_SUCCESS) {
    throw std::runtime_error(std::string(operation) + ": " + std::to_string(result));
  }
}

bool contains(const std::vector<const char*>& extensions, const char* name) {
  return std::ranges::any_of(extensions, [name](const char* value) {
    return std::strcmp(name, value) == 0;
  });
}

// Mirrors hwcontext_vulkan.c's feature requirements in the pinned FFmpeg SDK.
// These chains must live as long as AVVulkanDeviceContext, not on the init stack.
struct Features final {
  VkPhysicalDeviceFeatures2 device{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  VkPhysicalDeviceVulkan11Features vulkan_1_1{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
  VkPhysicalDeviceVulkan12Features vulkan_1_2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  VkPhysicalDeviceVulkan13Features vulkan_1_3{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  VkPhysicalDeviceTimelineSemaphoreFeatures timeline_semaphore{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
  VkPhysicalDeviceShaderSubgroupRotateFeaturesKHR subgroup_rotate{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SUBGROUP_ROTATE_FEATURES_KHR};
  VkPhysicalDeviceHostImageCopyFeaturesEXT host_image_copy{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_IMAGE_COPY_FEATURES_EXT};
#ifdef VK_EXT_shader_long_vector
  VkPhysicalDeviceShaderLongVectorFeaturesEXT long_vector{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_FEATURES_EXT};
#endif
#ifdef VK_EXT_shader_replicated_composites
  VkPhysicalDeviceShaderReplicatedCompositesFeaturesEXT replicated_composites{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_REPLICATED_COMPOSITES_FEATURES_EXT};
#endif
#ifdef VK_EXT_zero_initialize_device_memory
  VkPhysicalDeviceZeroInitializeDeviceMemoryFeaturesEXT zero_initialize{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_DEVICE_MEMORY_FEATURES_EXT};
#endif
#ifdef VK_KHR_shader_expect_assume
  VkPhysicalDeviceShaderExpectAssumeFeaturesKHR expect_assume{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_EXPECT_ASSUME_FEATURES_KHR};
#endif
  VkPhysicalDeviceVideoMaintenance1FeaturesKHR video_maintenance_1{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_MAINTENANCE_1_FEATURES_KHR};
#ifdef VK_KHR_video_maintenance2
  VkPhysicalDeviceVideoMaintenance2FeaturesKHR video_maintenance_2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_MAINTENANCE_2_FEATURES_KHR};
#endif
#ifdef VK_KHR_video_decode_vp9
  VkPhysicalDeviceVideoDecodeVP9FeaturesKHR vp9_decode{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_DECODE_VP9_FEATURES_KHR};
#endif
#ifdef VK_KHR_video_encode_av1
  VkPhysicalDeviceVideoEncodeAV1FeaturesKHR av1_encode{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_ENCODE_AV1_FEATURES_KHR};
#endif
  VkPhysicalDeviceShaderObjectFeaturesEXT shader_object{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT};
  VkPhysicalDeviceCooperativeMatrixFeaturesKHR cooperative_matrix{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
  VkPhysicalDeviceShaderAtomicFloatFeaturesEXT atomic_float{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT};
  VkPhysicalDeviceWorkgroupMemoryExplicitLayoutFeaturesKHR explicit_mem_layout{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR};
#ifdef VK_KHR_shader_relaxed_extended_instruction
  VkPhysicalDeviceShaderRelaxedExtendedInstructionFeaturesKHR relaxed_extended_instruction{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_RELAXED_EXTENDED_INSTRUCTION_FEATURES_KHR};
#endif
#ifdef VK_KHR_internally_synchronized_queues
  VkPhysicalDeviceInternallySynchronizedQueuesFeaturesKHR internal_queue_sync{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INTERNALLY_SYNCHRONIZED_QUEUES_FEATURES_KHR};
#endif

  void chain(const std::vector<const char*>& extensions) {
    void** tail = &device.pNext;
    const auto append = [&tail](auto& feature) {
      *tail = &feature;
      tail = &feature.pNext;
    };
    append(vulkan_1_1);
    append(vulkan_1_2);
    append(vulkan_1_3);
    if (contains(extensions, VK_KHR_SHADER_SUBGROUP_ROTATE_EXTENSION_NAME)) {
      append(subgroup_rotate);
    }
    if (contains(extensions, VK_EXT_HOST_IMAGE_COPY_EXTENSION_NAME)) {
      append(host_image_copy);
    }
#ifdef VK_EXT_shader_long_vector
    if (contains(extensions, VK_EXT_SHADER_LONG_VECTOR_EXTENSION_NAME)) {
      append(long_vector);
    }
#endif
#ifdef VK_EXT_shader_replicated_composites
    if (contains(extensions, VK_EXT_SHADER_REPLICATED_COMPOSITES_EXTENSION_NAME)) {
      append(replicated_composites);
    }
#endif
#ifdef VK_EXT_zero_initialize_device_memory
    if (contains(extensions, VK_EXT_ZERO_INITIALIZE_DEVICE_MEMORY_EXTENSION_NAME)) {
      append(zero_initialize);
    }
#endif
#ifdef VK_KHR_shader_expect_assume
    if (contains(extensions, VK_KHR_SHADER_EXPECT_ASSUME_EXTENSION_NAME)) {
      append(expect_assume);
    }
#endif
    if (contains(extensions, VK_KHR_VIDEO_MAINTENANCE_1_EXTENSION_NAME)) {
      append(video_maintenance_1);
    }
#ifdef VK_KHR_video_maintenance2
    if (contains(extensions, VK_KHR_VIDEO_MAINTENANCE_2_EXTENSION_NAME)) {
      append(video_maintenance_2);
    }
#endif
#ifdef VK_KHR_video_decode_vp9
    if (contains(extensions, VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME)) {
      append(vp9_decode);
    }
#endif
#ifdef VK_KHR_video_encode_av1
    if (contains(extensions, VK_KHR_VIDEO_ENCODE_AV1_EXTENSION_NAME)) {
      append(av1_encode);
    }
#endif
    if (contains(extensions, VK_EXT_SHADER_OBJECT_EXTENSION_NAME)) {
      append(shader_object);
    }
    if (contains(extensions, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME)) {
      append(cooperative_matrix);
    }
    if (contains(extensions, VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME)) {
      append(atomic_float);
    }
    if (contains(extensions, VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME)) {
      append(explicit_mem_layout);
    }
#ifdef VK_KHR_shader_relaxed_extended_instruction
    if (contains(extensions, VK_KHR_SHADER_RELAXED_EXTENDED_INSTRUCTION_EXTENSION_NAME)) {
      append(relaxed_extended_instruction);
    }
#endif
#ifdef VK_KHR_internally_synchronized_queues
    if (contains(extensions, VK_KHR_INTERNALLY_SYNCHRONIZED_QUEUES_EXTENSION_NAME)) {
      append(internal_queue_sync);
    }
#endif
  }

  void select(const Features& supported) {
    device.features.shaderImageGatherExtended = supported.device.features.shaderImageGatherExtended;
    device.features.shaderStorageImageReadWithoutFormat = supported.device.features.shaderStorageImageReadWithoutFormat;
    device.features.shaderStorageImageWriteWithoutFormat = supported.device.features.shaderStorageImageWriteWithoutFormat;
    device.features.shaderStorageImageExtendedFormats = supported.device.features.shaderStorageImageExtendedFormats;
    device.features.fragmentStoresAndAtomics = supported.device.features.fragmentStoresAndAtomics;
    device.features.vertexPipelineStoresAndAtomics = supported.device.features.vertexPipelineStoresAndAtomics;
    device.features.shaderInt64 = supported.device.features.shaderInt64;
    device.features.shaderInt16 = supported.device.features.shaderInt16;
    device.features.shaderFloat64 = supported.device.features.shaderFloat64;
    vulkan_1_1.samplerYcbcrConversion = supported.vulkan_1_1.samplerYcbcrConversion;
    vulkan_1_1.storagePushConstant16 = supported.vulkan_1_1.storagePushConstant16;
    vulkan_1_1.storageBuffer16BitAccess = supported.vulkan_1_1.storageBuffer16BitAccess;
    vulkan_1_1.uniformAndStorageBuffer16BitAccess = supported.vulkan_1_1.uniformAndStorageBuffer16BitAccess;
    vulkan_1_2.timelineSemaphore = supported.vulkan_1_2.timelineSemaphore;
    vulkan_1_2.scalarBlockLayout = supported.vulkan_1_2.scalarBlockLayout;
    vulkan_1_2.bufferDeviceAddress = supported.vulkan_1_2.bufferDeviceAddress;
    vulkan_1_2.hostQueryReset = supported.vulkan_1_2.hostQueryReset;
    vulkan_1_2.storagePushConstant8 = supported.vulkan_1_2.storagePushConstant8;
    vulkan_1_2.shaderInt8 = supported.vulkan_1_2.shaderInt8;
    vulkan_1_2.storageBuffer8BitAccess = supported.vulkan_1_2.storageBuffer8BitAccess;
    vulkan_1_2.uniformAndStorageBuffer8BitAccess = supported.vulkan_1_2.uniformAndStorageBuffer8BitAccess;
    vulkan_1_2.shaderFloat16 = supported.vulkan_1_2.shaderFloat16;
    vulkan_1_2.shaderBufferInt64Atomics = supported.vulkan_1_2.shaderBufferInt64Atomics;
    vulkan_1_2.shaderSharedInt64Atomics = supported.vulkan_1_2.shaderSharedInt64Atomics;
    vulkan_1_2.vulkanMemoryModel = supported.vulkan_1_2.vulkanMemoryModel;
    vulkan_1_2.vulkanMemoryModelDeviceScope = supported.vulkan_1_2.vulkanMemoryModelDeviceScope;
    vulkan_1_2.vulkanMemoryModelAvailabilityVisibilityChains = supported.vulkan_1_2.vulkanMemoryModelAvailabilityVisibilityChains;
    vulkan_1_2.uniformBufferStandardLayout = supported.vulkan_1_2.uniformBufferStandardLayout;
    vulkan_1_2.runtimeDescriptorArray = supported.vulkan_1_2.runtimeDescriptorArray;
    vulkan_1_2.shaderSubgroupExtendedTypes = supported.vulkan_1_2.shaderSubgroupExtendedTypes;
    vulkan_1_2.shaderUniformBufferArrayNonUniformIndexing = supported.vulkan_1_2.shaderUniformBufferArrayNonUniformIndexing;
    vulkan_1_2.shaderSampledImageArrayNonUniformIndexing = supported.vulkan_1_2.shaderSampledImageArrayNonUniformIndexing;
    vulkan_1_2.shaderStorageBufferArrayNonUniformIndexing = supported.vulkan_1_2.shaderStorageBufferArrayNonUniformIndexing;
    vulkan_1_2.shaderStorageImageArrayNonUniformIndexing = supported.vulkan_1_2.shaderStorageImageArrayNonUniformIndexing;
    vulkan_1_3.dynamicRendering = supported.vulkan_1_3.dynamicRendering;
    vulkan_1_3.maintenance4 = supported.vulkan_1_3.maintenance4;
    vulkan_1_3.synchronization2 = supported.vulkan_1_3.synchronization2;
    vulkan_1_3.computeFullSubgroups = supported.vulkan_1_3.computeFullSubgroups;
    vulkan_1_3.subgroupSizeControl = supported.vulkan_1_3.subgroupSizeControl;
    vulkan_1_3.shaderZeroInitializeWorkgroupMemory = supported.vulkan_1_3.shaderZeroInitializeWorkgroupMemory;
    subgroup_rotate.shaderSubgroupRotate = supported.subgroup_rotate.shaderSubgroupRotate;
    host_image_copy.hostImageCopy = supported.host_image_copy.hostImageCopy;
#ifdef VK_EXT_shader_long_vector
    long_vector.longVector = supported.long_vector.longVector;
#endif
#ifdef VK_EXT_shader_replicated_composites
    replicated_composites.shaderReplicatedComposites = supported.replicated_composites.shaderReplicatedComposites;
#endif
#ifdef VK_EXT_zero_initialize_device_memory
    zero_initialize.zeroInitializeDeviceMemory = supported.zero_initialize.zeroInitializeDeviceMemory;
#endif
    video_maintenance_1.videoMaintenance1 = supported.video_maintenance_1.videoMaintenance1;
#ifdef VK_KHR_video_maintenance2
    video_maintenance_2.videoMaintenance2 = supported.video_maintenance_2.videoMaintenance2;
#endif
#ifdef VK_KHR_video_decode_vp9
    vp9_decode.videoDecodeVP9 = supported.vp9_decode.videoDecodeVP9;
#endif
#ifdef VK_KHR_video_encode_av1
    av1_encode.videoEncodeAV1 = supported.av1_encode.videoEncodeAV1;
#endif
    shader_object.shaderObject = supported.shader_object.shaderObject;
    cooperative_matrix.cooperativeMatrix = supported.cooperative_matrix.cooperativeMatrix;
    atomic_float.shaderBufferFloat32Atomics = supported.atomic_float.shaderBufferFloat32Atomics;
    atomic_float.shaderBufferFloat32AtomicAdd = supported.atomic_float.shaderBufferFloat32AtomicAdd;
    explicit_mem_layout.workgroupMemoryExplicitLayout = supported.explicit_mem_layout.workgroupMemoryExplicitLayout;
    explicit_mem_layout.workgroupMemoryExplicitLayoutScalarBlockLayout = supported.explicit_mem_layout.workgroupMemoryExplicitLayoutScalarBlockLayout;
    explicit_mem_layout.workgroupMemoryExplicitLayout8BitAccess = supported.explicit_mem_layout.workgroupMemoryExplicitLayout8BitAccess;
    explicit_mem_layout.workgroupMemoryExplicitLayout16BitAccess = supported.explicit_mem_layout.workgroupMemoryExplicitLayout16BitAccess;
#ifdef VK_KHR_shader_relaxed_extended_instruction
    relaxed_extended_instruction.shaderRelaxedExtendedInstruction = supported.relaxed_extended_instruction.shaderRelaxedExtendedInstruction;
#endif
#ifdef VK_KHR_shader_expect_assume
    expect_assume.shaderExpectAssume = supported.expect_assume.shaderExpectAssume;
#endif
#ifdef VK_KHR_internally_synchronized_queues
    internal_queue_sync.internallySynchronizedQueues = supported.internal_queue_sync.internallySynchronizedQueues;
#endif
  }
};

struct Device final {
  VkInstance instance{};
  VkDevice device{};
  Features features;
  std::vector<const char*> instance_extensions;
  std::vector<const char*> device_extensions;
  // The enabled device extensions FFmpeg is told about (see kFfmpegExportsFrames).
  std::vector<const char*> ffmpeg_device_extensions;
  VideoVulkanQueue transfer;
  VideoVulkanQueue compute;

  ~Device() {
    // AVBufferRef ownership ensures every frame/submit has finished first.
    if (device) {
      vkDestroyDevice(device, nullptr);
    }
    if (instance) {
      vkDestroyInstance(instance, nullptr);
    }
  }
};

// Decoded planes are exported to the renderer device through this extension.
#ifdef _WIN32
constexpr const char* kExternalMemoryExtension = "VK_KHR_external_memory_win32";
#else
constexpr const char* kExternalMemoryExtension = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
#endif

// Whether FFmpeg may back its own frames with exportable memory. It does so for every frame pool,
// including the decoder's output pictures, once it is told the export extension is enabled.
// Windows (NVIDIA 581.57, RTX 4090, measured 2026-11-22): AV1 decoded into such pictures randomly
// came back without luma (black with correct chroma), and the frames predicted from them stayed
// dark: FFmpeg's own ffmpeg.exe -hwaccel vulkan, 4 of 12 runs alone and 24 of 24 with six at once;
// a build whose pictures are not exportable, 0 of 60. Vecto never exports FFmpeg's frames there: it
// copies the planes into its own exportable images (copy_video_vulkan_frame), so the device keeps
// the extension and FFmpeg is not told about it. Linux was not measured and recording uses
// FFmpeg's exportable frames, so it keeps them.
#ifdef _WIN32
constexpr bool kFfmpegExportsFrames = false;
#else
constexpr bool kFfmpegExportsFrames = true;
#endif

// The extensions FFmpeg's hwcontext can use. The names are static strings.
std::vector<const char*> optional_extensions(bool device) {
  int count{};
  const char** names = device ? av_vk_get_optional_device_extensions(&count)
                              : av_vk_get_optional_instance_extensions(&count);
  if (!names) {
    throw std::bad_alloc();
  }
  std::vector<const char*> result(names, names + count);
  av_free(names);
  return result;
}

std::vector<const char*> extensions(VkPhysicalDevice physical) {
  std::uint32_t count{};
  if (physical) {
    check(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr), "Video extensions");
  } else {
    check(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr), "Video instance extensions");
  }
  std::vector<VkExtensionProperties> available(count);
  if (physical) {
    check(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, available.data()), "Video extensions");
  } else {
    check(vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data()), "Video instance extensions");
  }
  std::vector<const char*> enabled;
  for (const char* name : optional_extensions(physical != VK_NULL_HANDLE)) {
    if (std::ranges::any_of(available, [name](const auto& extension) {
          return std::strcmp(extension.extensionName, name) == 0;
        })) {
      enabled.push_back(name);
    }
  }
  // DMA-BUF producers can use another API/driver. Import ownership belongs to
  // FOREIGN, rather than assuming a matching Vulkan device/driver UUID.
  if (physical && std::ranges::any_of(available, [](const auto& extension) {
        return std::strcmp(extension.extensionName, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME) == 0;
      })) {
    enabled.push_back(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME);
  }
  return enabled;
}

void create_queues(AVVulkanDeviceContext& context, Device& owner, VkDeviceCreateInfo& create,
                   std::vector<VkDeviceQueueCreateInfo>& queues,
                   std::vector<std::vector<float>>& priorities) {
  std::uint32_t count{};
  vkGetPhysicalDeviceQueueFamilyProperties2(context.phys_dev, &count, nullptr);
  std::vector<VkQueueFamilyProperties2> families(count);
  std::vector<VkQueueFamilyVideoPropertiesKHR> video(count);
  std::vector<unsigned> uses(count);
  for (unsigned i = 0; i < count; ++i) {
    video[i].sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_VIDEO_PROPERTIES_KHR;
    families[i].sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2;
    families[i].pNext = &video[i];
  }
  vkGetPhysicalDeviceQueueFamilyProperties2(context.phys_dev, &count, families.data());
  // Prefer dedicated families, then unused ones, matching FFmpeg's default selection.
  const auto pick = [&](VkQueueFlags flag, VkVideoCodecOperationFlagsKHR operation) {
    unsigned best = count;
    unsigned score = std::numeric_limits<unsigned>::max();
    for (unsigned i = 0; i < count; ++i) {
      const auto flags = families[i].queueFamilyProperties.queueFlags;
      if (!(flags & flag) || (operation && !(video[i].videoCodecOperations & operation))) {
        continue;
      }
      const auto candidate = unsigned(std::popcount(operation ? video[i].videoCodecOperations : flags)) + uses[i];
      if (candidate < score) {
        best = i;
        score = candidate;
      }
    }
    if (best == count) {
      return;
    }
    ++uses[best];
    for (int i = 0; i < context.nb_qf; ++i) {
      if (context.qf[i].idx == int(best)) {
        context.qf[i].flags = VkQueueFlagBits(context.qf[i].flags | flag);
        context.qf[i].video_caps = VkVideoCodecOperationFlagBitsKHR(context.qf[i].video_caps | operation);
        return;
      }
    }
    auto& family = context.qf[context.nb_qf++];
    family.idx = int(best);
    family.num = int(families[best].queueFamilyProperties.queueCount);
    // FFmpeg limits graphics queues on NVIDIA to avoid extra graphics allocations.
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.phys_dev, &properties);
    if (flag == VK_QUEUE_GRAPHICS_BIT && properties.vendorID == 0x10de) {
      family.num = 1;
    }
    family.flags = VkQueueFlagBits(flag);
    family.video_caps = VkVideoCodecOperationFlagBitsKHR(operation);
  };
  pick(VK_QUEUE_GRAPHICS_BIT, 0);
  pick(VK_QUEUE_COMPUTE_BIT, 0);
  pick(VK_QUEUE_TRANSFER_BIT, 0);
  pick(VK_QUEUE_VIDEO_ENCODE_BIT_KHR, VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR);
  pick(VK_QUEUE_VIDEO_DECODE_BIT_KHR, VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR);
  pick(VK_QUEUE_VIDEO_ENCODE_BIT_KHR, VK_VIDEO_CODEC_OPERATION_ENCODE_H265_BIT_KHR);
  pick(VK_QUEUE_VIDEO_DECODE_BIT_KHR, VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR);
  pick(VK_QUEUE_VIDEO_DECODE_BIT_KHR, VK_VIDEO_CODEC_OPERATION_DECODE_VP9_BIT_KHR);
  pick(VK_QUEUE_VIDEO_ENCODE_BIT_KHR, VK_VIDEO_CODEC_OPERATION_ENCODE_AV1_BIT_KHR);
  pick(VK_QUEUE_VIDEO_DECODE_BIT_KHR, VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR);

  // Never submit to an FFmpeg queue. Reserve an extra queue in its transfer family.
  owner.transfer.family = VK_QUEUE_FAMILY_IGNORED;
  for (int i = 0; i < context.nb_qf; ++i) {
    auto& family = context.qf[i];
    const auto available = families[family.idx].queueFamilyProperties.queueCount;
    if (!(family.flags & VK_QUEUE_TRANSFER_BIT) || available < 2) {
      continue;
    }
    family.num = std::min(family.num, int(available - 1));
    owner.transfer.family = unsigned(family.idx);
    owner.transfer.index = unsigned(family.num);
    break;
  }
  if (owner.transfer.family == VK_QUEUE_FAMILY_IGNORED) {
    for (unsigned i = 0; i < count; ++i) {
      if (!uses[i] && (families[i].queueFamilyProperties.queueFlags &
                      (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT))) {
        owner.transfer.family = i;
        owner.transfer.index = 0;
        break;
      }
    }
  }
  if (owner.transfer.family == VK_QUEUE_FAMILY_IGNORED) {
    throw std::runtime_error("No private Vulkan video transfer queue; using software video");
  }
  owner.compute.family = VK_QUEUE_FAMILY_IGNORED;
  for (int i = 0; i < context.nb_qf; ++i) {
    auto& family = context.qf[i];
    if ((family.flags & VK_QUEUE_COMPUTE_BIT) && family.num > 1) {
      owner.compute.family = unsigned(family.idx);
      owner.compute.index = unsigned(--family.num);
      break;
    }
  }
  priorities.resize(count);
  for (int i = 0; i < context.nb_qf; ++i) {
    const auto& family = context.qf[i];
    priorities[family.idx].resize(family.num, 1.0f);
  }
  priorities[owner.transfer.family].resize(owner.transfer.index + 1, 1.0f);
  if (owner.compute.family != VK_QUEUE_FAMILY_IGNORED) {
    auto& values = priorities[owner.compute.family];
    values.resize(std::max(values.size(), std::size_t(owner.compute.index + 1)), 1.0f);
  }
  for (unsigned i = 0; i < count; ++i) {
    if (priorities[i].empty()) {
      continue;
    }
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = i;
    queue.queueCount = unsigned(priorities[i].size());
    queue.pQueuePriorities = priorities[i].data();
    queues.push_back(queue);
  }
  create.queueCreateInfoCount = unsigned(queues.size());
  create.pQueueCreateInfos = queues.data();
}

AVBufferRef* create_device() {
  AVBufferRef* reference = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_VULKAN);
  if (!reference) {
    return nullptr;
  }
  auto* context = reinterpret_cast<AVHWDeviceContext*>(reference->data);
  auto* vk = static_cast<AVVulkanDeviceContext*>(context->hwctx);
  try {
    auto owner = std::make_unique<Device>();
    context->user_opaque = owner.get();
    context->free = [](AVHWDeviceContext* device) { delete static_cast<Device*>(device->user_opaque); };
    auto* state = owner.release();
    state->instance_extensions = extensions(VK_NULL_HANDLE);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Vecto video";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo instance{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance.pApplicationInfo = &app;
    instance.enabledExtensionCount = unsigned(state->instance_extensions.size());
    instance.ppEnabledExtensionNames = state->instance_extensions.data();
    check(vkCreateInstance(&instance, nullptr, &state->instance), "Create video instance");
    vk->inst = state->instance;
    vk->get_proc_addr = vkGetInstanceProcAddr;
    std::uint32_t count{};
    check(vkEnumeratePhysicalDevices(vk->inst, &count, nullptr), "Find video device");
    if (!count) {
      throw std::runtime_error("No Vulkan video physical device");
    }
    std::vector<VkPhysicalDevice> physical(count);
    check(vkEnumeratePhysicalDevices(vk->inst, &count, physical.data()), "Find video device");
    // The previous av_hwdevice_ctx_create(nullptr) selected physical-device index 0.
    vk->phys_dev = physical.front();
    state->device_extensions = extensions(vk->phys_dev);
    if (!contains(state->device_extensions, VK_KHR_VIDEO_DECODE_AV1_EXTENSION_NAME) ||
        !contains(state->device_extensions, kExternalMemoryExtension)) {
      throw std::runtime_error("Vulkan AV1 decode/export unavailable");
    }
    Features supported;
    supported.chain(state->device_extensions);
    vkGetPhysicalDeviceFeatures2(vk->phys_dev, &supported.device);
    state->features.chain(state->device_extensions);
    state->features.select(supported);
    if (!state->features.vulkan_1_2.timelineSemaphore || !state->features.vulkan_1_3.synchronization2) {
      throw std::runtime_error("Vulkan video timeline/synchronization2 unavailable");
    }
    VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    create.pNext = &state->features.device;
    create.enabledExtensionCount = unsigned(state->device_extensions.size());
    create.ppEnabledExtensionNames = state->device_extensions.data();
    std::vector<VkDeviceQueueCreateInfo> queues;
    std::vector<std::vector<float>> priorities;
    create_queues(*vk, *state, create, queues, priorities);
    check(vkCreateDevice(vk->phys_dev, &create, nullptr, &state->device), "Create video device");
    vk->act_dev = state->device;
    vk->device_features = state->features.device;
    vk->enabled_inst_extensions = state->instance_extensions.data();
    vk->nb_enabled_inst_extensions = int(state->instance_extensions.size());
    state->ffmpeg_device_extensions = state->device_extensions;
    if (!kFfmpegExportsFrames) {
      std::erase_if(state->ffmpeg_device_extensions, [](const char* name) {
        return std::strcmp(name, kExternalMemoryExtension) == 0;
      });
    }
    vk->enabled_dev_extensions = state->ffmpeg_device_extensions.data();
    vk->nb_enabled_dev_extensions = int(state->ffmpeg_device_extensions.size());
    vkGetDeviceQueue(vk->act_dev, state->transfer.family, state->transfer.index, &state->transfer.queue);
    if (state->compute.family != VK_QUEUE_FAMILY_IGNORED) {
      vkGetDeviceQueue(vk->act_dev, state->compute.family, state->compute.index, &state->compute.queue);
    }
    if (av_hwdevice_ctx_init(reference) < 0) {
      throw std::runtime_error("Initialize FFmpeg on the Vecto video device");
    }
    av_log(context, AV_LOG_INFO, "Vecto private video transfer queue: family %u index %u\n",
           state->transfer.family, state->transfer.index);
    return reference;
  } catch (const std::exception& error) {
    av_log(context, AV_LOG_WARNING, "Vecto Vulkan video unavailable: %s\n", error.what());
    av_buffer_unref(&reference);
    return nullptr;
  }
}
} // namespace

AVBufferRef* video_vulkan_device() {
  struct Reference final {
    AVBufferRef* value{create_device()};
    ~Reference() { av_buffer_unref(&value); }
  };
  // One process-wide video device, shared by playback and recording. Refcounted
  // children keep it alive even if they outlive this cache during shutdown.
  static const Reference device;
  return device.value ? av_buffer_ref(device.value) : nullptr;
}

VideoVulkanQueue& video_vulkan_transfer_queue(AVHWDeviceContext& context) {
  if (context.type != AV_HWDEVICE_TYPE_VULKAN || !context.user_opaque) {
    throw std::runtime_error("Video frame does not belong to Vecto's Vulkan device");
  }
  return static_cast<Device*>(context.user_opaque)->transfer;
}
VideoVulkanQueue& video_vulkan_compute_queue(AVHWDeviceContext& context) {
  if (context.type != AV_HWDEVICE_TYPE_VULKAN || !context.user_opaque) {
    throw std::runtime_error("Recording does not belong to Vecto's Vulkan device");
  }
  auto& queue = static_cast<Device*>(context.user_opaque)->compute;
  if (!queue.queue) {
    throw std::runtime_error("No private Vulkan compute queue for recording");
  }
  return queue;
}
} // namespace vecto::application
