#pragma once
#include "video_host_frame.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
struct AVFrame;
struct SwsContext;

namespace vecto::application {
// Copies the 4:2:0 planes of a decoded frame in system memory (a software frame
// or a downloaded hardware frame) into the renderer's VideoHostFrame layout;
// `properties` supplies the color tags. Null for other layouts.
[[nodiscard]] std::shared_ptr<VideoHostFrame> video_host_planes(const AVFrame& host, const AVFrame& properties,
    std::function<std::shared_ptr<const core::ImagePixels>()> software_decode);
// The analyzer's exact luma (core::AnalysisLuma) of SDR host planes, without a
// working-space image: the managed path's swscale Y'CbCr -> R'G'B' conversion,
// then per-code tables of the bundled OCIO sRGB -> linear transfer rounded
// through half floats, the Rec. 709 luminance, square root and 8-bit rounding.
// Hardware and software planes share one planar swscale input.
class VideoAnalysisLuma final {
 public:
  VideoAnalysisLuma() = default;
  ~VideoAnalysisLuma();
  VideoAnalysisLuma(const VideoAnalysisLuma&) = delete;
  VideoAnalysisLuma& operator=(const VideoAnalysisLuma&) = delete;
  // HDR or wide-gamut sources keep the managed half-float path.
  [[nodiscard]] static bool supports(const VideoColor& color) noexcept { return !color.hdr() && color.bit_depth <= 16; }
  [[nodiscard]] std::shared_ptr<const core::AnalysisLuma> convert(const VideoHostFrame&);
 private:
  SwsContext* scale_{};
  std::vector<std::uint8_t> planar_, rgb_;
};
} // namespace vecto::application
