#pragma once
#include "video_vulkan_frame.hpp"
#include "video_vulkan_device.hpp"
extern "C" {
#include <libavutil/buffer.h>
#include <libavutil/frame.h>
}
namespace vecto::application {
std::shared_ptr<const VideoVulkanFrame> copy_video_vulkan_frame(const AVFrame& frame,
    std::function<std::shared_ptr<const core::ImagePixels>()> software_decode);
} // namespace vecto::application
