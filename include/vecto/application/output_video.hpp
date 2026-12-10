#pragma once
#include "output_encoding.hpp"
#include "vecto/core/editorial_audio.hpp"

namespace vecto::application {
// One configuration produces one video. The caller evaluates immutable captured
// intent at each requested frame and supplies ordered, bounded opaque sRGB
// RGBA16 UNORM rows. The renderer owns matting and the OCIO delivery transfer;
// the encoder must not apply a second transfer.
using OutputVideoPixel = std::array<std::uint16_t,4>;
using OutputVideoRowConsumer = std::function<void(std::uint32_t,std::span<const OutputVideoPixel>)>;
using OutputVideoFrames = std::function<void(unsigned,const OutputVideoRowConsumer&)>;
struct OutputVideoAudio {
  std::shared_ptr<const core::EditorialAudioMix> mix;
  double start_seconds{};
};
void validate_av1_output(std::uint32_t width,std::uint32_t height,double fps,const core::Av1Settings&);
[[nodiscard]] EncodedOutput encode_av1_file(const std::filesystem::path&,std::uint32_t width,
    std::uint32_t height,double fps,unsigned frames,const core::Av1Settings&,
    const OutputVideoFrames&,std::stop_token = {},std::function<void()> verifying = {},
    const OutputVideoAudio& audio = {});
[[nodiscard]] EncodedOutput encode_video_file(const std::filesystem::path&,std::uint32_t width,
    std::uint32_t height,double fps,unsigned frames,const core::RasterExportPreset&,
    const OutputVideoFrames&,std::stop_token = {},std::function<void()> verifying = {},
    const OutputVideoAudio& audio = {});
} // namespace vecto::application
