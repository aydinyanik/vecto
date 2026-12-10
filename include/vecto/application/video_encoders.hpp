#pragma once
#include <filesystem>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {
struct VideoEncoder final { std::string name,codec,description; };
struct VideoEncoderCatalog final {
  std::vector<VideoEncoder> encoders;
  std::vector<std::string> muxers;
};
// Run on a worker. Only the selected executable supplies the capabilities.
[[nodiscard]] VideoEncoderCatalog discover_video_encoders(const std::filesystem::path&,std::stop_token = {});
[[nodiscard]] std::vector<std::string> video_encoder_containers(const VideoEncoderCatalog&,std::string_view codec);
// Frames reach the encoder in `pixels`. A non-empty `device` names the FFmpeg hardware
// device type whose surfaces the encoder requires; `pixels` is then the upload layout.
struct VideoEncoderInput final { std::string pixels,device; };
[[nodiscard]] VideoEncoderInput video_encoder_input(const std::filesystem::path&,std::string_view encoder,
    std::string_view codec,std::stop_token = {});
} // namespace vecto::application
