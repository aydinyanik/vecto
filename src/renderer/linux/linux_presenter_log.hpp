#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace vecto::renderer::linux_platform {

class SharedVulkanContext;

// Configured once by the desktop before creating any canvas.
void configure_presenter_log(std::filesystem::path directory, std::string build);
void log_presenter_failure(std::string_view error, const SharedVulkanContext* gpu) noexcept;

}  // namespace vecto::renderer::linux_platform
