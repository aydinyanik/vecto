#pragma once
#include "../composition_presenter_types.hpp"
#include <vulkan/vulkan_core.h>
#include <span>
class GrDirectContext;
namespace vecto::renderer::linux_platform {
struct PresenterFrameSlot { VkFence fence{}; VkSemaphore acquired{}; bool pending{}; };
[[nodiscard]] bool gpu_frames_idle(std::span<const PresenterFrameSlot>);
[[nodiscard]] VkResult wait_gpu_frame(VkDevice, PresenterFrameSlot&, std::uint64_t timeout);
[[nodiscard]] VkResult wait_gpu_frames(VkDevice, std::span<PresenterFrameSlot>, std::uint64_t timeout);
[[nodiscard]] VkResult poll_gpu_frames(VkDevice, std::span<PresenterFrameSlot>);
[[nodiscard]] PresenterResources canvas_resources(GrDirectContext*, VkPhysicalDevice, bool memory_budget, bool app_textures) noexcept;
// Playback starts: spare upload staging ready before playback from RAM peaks (TransferMemoryPool::prepare_uploads).
void prepare_playback_uploads() noexcept;
}
