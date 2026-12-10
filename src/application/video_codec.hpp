#pragma once
#include "video_color.hpp"
#include "vecto/application/recording.hpp"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}
#include <stdexcept>

namespace vecto::application {
inline void video_check(int result, const char* operation) {
  if (result >= 0) return;
  char message[AV_ERROR_MAX_STRING_SIZE]{};
  av_strerror(result, message, sizeof(message));
  throw std::runtime_error(std::string(operation) + ": " + message);
}
inline std::string media_path(const std::filesystem::path& path) {
  const auto u8 = path.u8string(); return {u8.begin(), u8.end()};
}
// Unspecified tags keep the established BT.709/sRGB interpretation.
inline VideoColor video_color(const AVFrame& frame, unsigned bit_depth) {
  VideoColor color;
  color.bit_depth = bit_depth; color.full_range = frame.color_range == AVCOL_RANGE_JPEG;
  if (frame.colorspace == AVCOL_SPC_BT2020_NCL) { color.kr = .2627F; color.kb = .0593F; }
  else if (frame.colorspace == AVCOL_SPC_BT470BG || frame.colorspace == AVCOL_SPC_SMPTE170M) { color.kr = .299F; color.kb = .114F; }
  switch (frame.color_trc) {
    case AVCOL_TRC_SMPTE2084:
      color.transfer = VideoTransfer::pq;
      break;
    case AVCOL_TRC_ARIB_STD_B67:
      color.transfer = VideoTransfer::hlg;
      break;
    case AVCOL_TRC_LINEAR:
    case AVCOL_TRC_LOG:
    case AVCOL_TRC_LOG_SQRT:
    case AVCOL_TRC_SMPTE428:
      throw std::runtime_error("Unsupported declared video transfer characteristic");
    default:
      // Preserve the established approximation for SDR broadcast transfers.
      color.transfer = VideoTransfer::srgb;
      break;
  }
  color.bt2020 = frame.color_primaries == AVCOL_PRI_BT2020;
  return color;
}
struct VideoCodec final {
  AVFormatContext* format{};
  AVCodecContext* codec{};
  AVFrame* frame{av_frame_alloc()};
  AVPacket* packet{av_packet_alloc()};
  SwsContext* scale{};
  bool output{};
  ~VideoCodec() {
    sws_freeContext(scale); av_packet_free(&packet); av_frame_free(&frame);
    avcodec_free_context(&codec);
    if (output) {
      if (format && format->pb) avio_closep(&format->pb);
      avformat_free_context(format);
    } else avformat_close_input(&format);
  }
  VideoCodec() {
    if (!frame || !packet) {
      av_packet_free(&packet);
      av_frame_free(&frame);
      throw std::bad_alloc();
    }
  }
  VideoCodec(const VideoCodec&) = delete;
};
} // namespace vecto::application
