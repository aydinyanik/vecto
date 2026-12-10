#pragma once
#include "video_color.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace vecto::application {
// Decoded 4:2:0 video planes in RAM, laid out like VideoVulkanFrame's planes:
// 8-bit R8/RG8 or MSB-aligned 16-bit R16/RG16 rows (chroma interleaved in a
// two-plane frame). Playback-cache scenes hold these instead of GPU planes, so
// frames waiting to be rendered cost RAM; the renderer uploads them on draw.
struct VideoHostPlane final {
  std::vector<std::uint8_t> bytes;
  unsigned width{}, height{}, row_bytes{}, channels{1};
};
class VideoHostFrame final : public core::ExternalImage, public core::AnalysisLumaCarrier,
                             public core::ReducedColorCarrier {
 public:
  std::array<VideoHostPlane, 3> planes;
  unsigned plane_count{};
  VideoColor color;
  std::function<std::shared_ptr<const core::ImagePixels>()> software_decode;
  // Motion-analysis frames also carry the analyzer's luma (see core::AnalysisLuma).
  std::shared_ptr<const core::AnalysisLuma> luma;
  std::shared_ptr<const core::AnalysisLuma> analysis_luma() const noexcept override { return luma; }
  // SDR planes only (video_host_color.cpp); HDR frames answer false.
  bool reduced_srgb(std::uint32_t source_width, std::uint32_t source_height, std::uint32_t width, std::uint32_t height,
      std::vector<std::uint8_t>& rgb) const override;
  std::size_t byte_size() const noexcept override {
    std::size_t bytes = luma ? luma->bytes.size() : 0;
    for (unsigned i = 0; i < plane_count; ++i) bytes += planes[i].bytes.size();
    return bytes;
  }
  bool device_memory() const noexcept override { return false; }
  std::shared_ptr<const core::ImagePixels> cpu_pixels() const override {
    std::lock_guard lock(mutex_);
    if (auto pixels = cpu_.lock()) return pixels;
    auto pixels = software_decode(); cpu_ = pixels; return pixels;
  }
 private:
  mutable std::mutex mutex_;
  mutable std::weak_ptr<const core::ImagePixels> cpu_;
};
} // namespace vecto::application
