#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace vecto::core {
// Delivery options are captured per render configuration, not sampled animation.
struct FfmpegSettings final {
  std::string encoder{"rawvideo"}, codec{"rawvideo"}, container{"nut"};
  std::uint32_t bitrate_kbps{4000};
  friend bool operator==(const FfmpegSettings&,const FfmpegSettings&)=default;
};
[[nodiscard]] inline bool valid_ffmpeg_identifier(std::string_view value) noexcept {
  return !value.empty() && value.size()<=100 && std::ranges::all_of(value,[](unsigned char c) {
    return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-';
  });
}
[[nodiscard]] inline bool valid_ffmpeg_settings(const FfmpegSettings& value) noexcept {
  return valid_ffmpeg_identifier(value.encoder) && valid_ffmpeg_identifier(value.codec) &&
      (value.container=="mp4" || value.container=="webm" || value.container=="matroska" ||
       value.container=="mov" || value.container=="avi" || value.container=="nut") &&
      value.bitrate_kbps>=1 && value.bitrate_kbps<=1000000;
}
[[nodiscard]] inline std::string_view ffmpeg_extension(const FfmpegSettings& value) noexcept {
  return value.container=="matroska" ? std::string_view("mkv") : std::string_view(value.container);
}
} // namespace vecto::core
