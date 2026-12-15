#include "linux_presenter_log.hpp"
#include "linux_vulkan_context.hpp"

#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <utility>

namespace vecto::renderer::linux_platform {
namespace {

namespace fs = std::filesystem;
constexpr std::uintmax_t max_log_bytes = 256 * 1024;
fs::path log_directory;
std::string build_info;
std::mutex log_mutex;

void write_gpu_details(std::ostream& out, const SharedVulkanContext& gpu) {
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(gpu.physical, &properties);
  const auto api = properties.apiVersion;
  out << "GPU: " << properties.deviceName << " (vendor 0x" << std::hex << properties.vendorID
      << ", device 0x" << properties.deviceID << ", raw driver 0x" << properties.driverVersion
      << std::dec << ")\nVulkan: " << VK_API_VERSION_MAJOR(api) << '.' << VK_API_VERSION_MINOR(api)
      << '.' << VK_API_VERSION_PATCH(api) << ", adapters enumerated: " << gpu.adapter.enumerated
      << "\nEnabled: " << std::boolalpha << "surface_maintenance1=" << gpu.surface_maintenance
      << ", swapchain_maintenance1=" << gpu.swapchain_maintenance
      << ", present_wait=" << gpu.present_wait << '\n';
}

}  // namespace

void configure_presenter_log(fs::path directory, std::string build) {
  log_directory = std::move(directory);
  build_info = std::move(build);
}

void log_presenter_failure(std::string_view error, const SharedVulkanContext* gpu) noexcept {
  try {
    if (log_directory.empty()) return;
    const std::lock_guard lock(log_mutex);
    fs::create_directories(log_directory);
    const auto path = log_directory / "renderer.log";
    if (fs::exists(path) && fs::file_size(path) >= max_log_bytes) {
      fs::rename(path, log_directory / "renderer.previous.log");
    }

    std::ofstream out(path, std::ios::app);
    if (!out) return;
    const auto now = std::time(nullptr);
    std::tm utc{};
#if defined(_WIN32)
    if (gmtime_s(&utc, &now) != 0) return;
#else
    if (!gmtime_r(&now, &utc)) return;
#endif
    out << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ") << ' ' << build_info
        << "\nVulkan presenter error: " << error << '\n';
    if (gpu && gpu->physical) {
      write_gpu_details(out, *gpu);
    } else {
      out << "GPU: canvas context unavailable\n";
    }
    out << '\n';
  } catch (...) {
    // Disk or allocation failures must not interrupt renderer recovery.
  }
}

}  // namespace vecto::renderer::linux_platform
