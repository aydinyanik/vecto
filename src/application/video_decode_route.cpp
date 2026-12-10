#include "video_decode_route.hpp"
#include "video_codec.hpp"
#include "vecto/application/video_runtime.hpp"

namespace vecto::application {
bool bundled_video_decodes(const std::filesystem::path& source) {
  struct Input final {
    AVFormatContext* format{};
    ~Input() { avformat_close_input(&format); }
  } input;
  if (avformat_open_input(&input.format, media_path(source).c_str(), nullptr, nullptr) < 0) return false;
  // Containers with header-declared streams need no decode probe; others do.
  auto stream = av_find_best_stream(input.format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (stream < 0 || input.format->streams[stream]->codecpar->codec_id == AV_CODEC_ID_NONE) {
    if (avformat_find_stream_info(input.format, nullptr) < 0) return false;
    stream = av_find_best_stream(input.format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (stream < 0) return false;
  }
  // Mirrors the decoder's choice: AV1 always needs the bundled software decoder.
  const auto codec = input.format->streams[stream]->codecpar->codec_id;
  return (codec == AV_CODEC_ID_AV1 ? avcodec_find_decoder_by_name("libaom-av1") : avcodec_find_decoder(codec)) != nullptr;
}
std::filesystem::path video_decode_executable(const std::filesystem::path& source) {
  if (external_video_directory().empty()) return {};
  if (builtin_video_decoder_preferred() && bundled_video_decodes(source)) return {};
  return video_executable("ffmpeg");
}
} // namespace vecto::application
