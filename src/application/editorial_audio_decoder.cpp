#include "editorial_audio_decoder.hpp"
#include "vecto/core/audio_stream.hpp"
#include "vecto/core/sound_audio.hpp"
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::application {
namespace {
void checked(int code, const char* operation) {
  if (code < 0) {
    char text[AV_ERROR_MAX_STRING_SIZE]{}; av_strerror(code, text, sizeof text);
    throw std::runtime_error(std::string(operation) + ": " + text);
  }
}
struct Decoder {
  AVFormatContext* format{};
  AVCodecContext* codec{};
  AVPacket* packet{av_packet_alloc()};
  AVFrame* frame{av_frame_alloc()};
  SwrContext* conversion{};
  std::stop_token stop;
  ~Decoder() {
    swr_free(&conversion); av_frame_free(&frame); av_packet_free(&packet);
    avcodec_free_context(&codec); avformat_close_input(&format);
  }
  int open(const std::filesystem::path& path, bool inspect) {
    format = avformat_alloc_context();
    if (!format || !packet || !frame) throw std::runtime_error("Editorial audio decoder allocation failed");
    format->interrupt_callback = {[](void* value) { return static_cast<Decoder*>(value)->stop.stop_requested() ? 1 : 0; }, this};
    const auto utf8 = path.u8string();
    checked(avformat_open_input(&format, reinterpret_cast<const char*>(utf8.c_str()), nullptr, nullptr), "Open editorial audio");
    if (inspect) checked(avformat_find_stream_info(format, nullptr), "Inspect editorial audio");
    return av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
  }
};
struct Description {
  std::filesystem::path path;
  int stream{}, channels{}, rate{};
  std::int64_t origin{};
  double duration{};
};
class Reader final : public core::AudioStreamReader {
 public:
  explicit Reader(Description description) : description_(std::move(description)) {}
  void read(std::int64_t first, std::span<float> output, std::stop_token stop) override {
    decoder_.stop = stop;
    if (stop.stop_requested()) throw std::runtime_error("Editorial audio decode cancelled");
    if (!decoder_.format) initialize();
    auto& d = decoder_;
    const auto* stream = d.format->streams[description_.stream];
    std::ranges::fill(output, 0.f);
    const auto end = first + static_cast<std::int64_t>(output.size() / description_.channels);
    // Every source-second has the same decode origin in playback, export and a
    // random seek. Warm the codec before the requested frame, then discard by PTS.
    // This also makes predictive-codec floating-point state chunk-independent.
    const auto warm = std::max<std::int64_t>(0, first - 2 * description_.rate);
    if (used_) {
      const auto timestamp = description_.origin + av_rescale_q(warm, AVRational{1, description_.rate}, stream->time_base);
      checked(av_seek_frame(d.format, description_.stream, timestamp, AVSEEK_FLAG_BACKWARD), "Seek editorial audio");
      avcodec_flush_buffers(d.codec); swr_close(d.conversion); checked(swr_init(d.conversion), "Reset audio conversion");
    } else if (warm > 0) {
      const auto timestamp = description_.origin + av_rescale_q(warm, AVRational{1, description_.rate}, stream->time_base);
      checked(av_seek_frame(d.format, description_.stream, timestamp, AVSEEK_FLAG_BACKWARD), "Seek editorial audio");
    }
    used_ = true;
    std::int64_t next = warm;
    bool done{}, draining{};
    while (!done) {
      if (stop.stop_requested()) throw std::runtime_error("Editorial audio decode cancelled");
      const auto received = avcodec_receive_frame(d.codec, d.frame);
      if (received == AVERROR_EOF) break;
      if (received == AVERROR(EAGAIN)) {
        int result{};
        do {
          av_packet_unref(d.packet);
          result = av_read_frame(d.format, d.packet);
        } while (result >= 0 && d.packet->stream_index != description_.stream && !stop.stop_requested());
        if (result == AVERROR_EOF) {
          if (draining) break;
          checked(avcodec_send_packet(d.codec, nullptr), "Flush editorial audio"); draining = true;
        } else {
          checked(result, "Read editorial audio");
          checked(avcodec_send_packet(d.codec, d.packet), "Submit editorial audio");
        }
        continue;
      }
      checked(received, "Decode editorial audio");
      if (d.frame->nb_samples < 0 || d.frame->nb_samples > 65536 || d.frame->sample_rate != description_.rate ||
          d.frame->ch_layout.nb_channels != description_.channels || d.frame->format != d.codec->sample_fmt)
        throw std::runtime_error("Changing or oversized editorial audio format is unsupported");
      auto* converted = reinterpret_cast<std::uint8_t*>(converted_.data());
      const auto count = swr_convert(d.conversion, &converted, 65568,
          const_cast<const std::uint8_t**>(d.frame->extended_data), d.frame->nb_samples);
      checked(count, "Convert editorial audio");
      auto position = next;
      if (d.frame->best_effort_timestamp != AV_NOPTS_VALUE)
        position = av_rescale_q(d.frame->best_effort_timestamp - description_.origin, stream->time_base, AVRational{1, description_.rate});
      next = position + count;
      const auto begin = std::max(first, position), finish = std::min(end, next);
      for (auto frame = begin; frame < finish; ++frame) for (int c = 0; c < description_.channels; ++c) {
        const auto value = converted_[std::size_t(frame - position) * description_.channels + c];
        output[std::size_t(frame - first) * description_.channels + c] = std::isfinite(value) ? value : 0.f;
      }
      done = next >= end;
      av_frame_unref(d.frame);
    }
    av_packet_unref(d.packet);
  }
 private:
  void initialize() {
    auto& d = decoder_;
    checked(d.open(description_.path, false), "Find editorial audio stream");
    const auto* stream = d.format->streams[description_.stream];
    const auto* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) throw std::runtime_error("Unsupported editorial audio codec");
    d.codec = avcodec_alloc_context3(codec);
    if (!d.codec) throw std::runtime_error("Editorial audio codec allocation failed");
    checked(avcodec_parameters_to_context(d.codec, stream->codecpar), "Inspect audio format");
    d.codec->pkt_timebase = stream->time_base; d.codec->thread_count = 1;
    checked(avcodec_open2(d.codec, codec, nullptr), "Open audio decoder");
    AVChannelLayout layout{}; av_channel_layout_default(&layout, description_.channels);
    const auto setup = swr_alloc_set_opts2(&d.conversion, &layout, AV_SAMPLE_FMT_FLT, description_.rate,
        &d.codec->ch_layout, d.codec->sample_fmt, description_.rate, 0, nullptr);
    av_channel_layout_uninit(&layout); checked(setup, "Configure audio conversion");
    checked(swr_init(d.conversion), "Initialize audio conversion");
    converted_.resize(std::size_t(65568) * description_.channels);
  }
  Description description_;
  Decoder decoder_;
  std::vector<float> converted_;
  bool used_{};
};
class Source final : public core::AudioStreamSource {
 public:
  explicit Source(Description description) : description_(std::move(description)) {}
  std::unique_ptr<core::AudioStreamReader> open() const override { return std::make_unique<Reader>(description_); }
 private:
  Description description_;
};
}
std::shared_ptr<const core::SoundAudioData> open_editorial_audio_stream(
    const std::filesystem::path& path, bool picture_origin, bool* has_audio, std::stop_token stop) {
  Decoder d; d.stop = stop;
  const auto index = d.open(path, true);
  if (has_audio && index == AVERROR_STREAM_NOT_FOUND) return {};
  checked(index, "Find editorial audio stream");
  if (has_audio) *has_audio = true;
  const auto* stream = d.format->streams[index];
  Description description{path, index, stream->codecpar->ch_layout.nb_channels, stream->codecpar->sample_rate};
  if (description.channels < 1 || description.channels > 2 || description.rate < 8000 || description.rate > 192000)
    throw std::runtime_error("Editorial audio requires supported mono/stereo audio at 8–192 kHz");
  description.origin = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
  if (picture_origin) {
    const auto video = av_find_best_stream(d.format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (video >= 0) {
      const auto* picture = d.format->streams[video];
      description.origin = picture->start_time == AV_NOPTS_VALUE ? 0 : av_rescale_q(picture->start_time, picture->time_base, stream->time_base);
    }
  }
  description.duration = stream->duration != AV_NOPTS_VALUE ? double(stream->duration) * av_q2d(stream->time_base) :
      double(d.format->duration) / AV_TIME_BASE;
  if (stream->start_time != AV_NOPTS_VALUE) description.duration += double(stream->start_time - description.origin) * av_q2d(stream->time_base);
  if (!std::isfinite(description.duration) || description.duration <= 0 || description.duration * description.rate > double(INT64_MAX / 2))
    throw std::runtime_error("Editorial audio duration is unavailable or invalid");
  auto data = std::make_shared<core::SoundAudioData>();
  data->sample_rate = description.rate; data->channels = description.channels;
  data->pcm_bits = 32; data->pcm_format = 3; data->duration = description.duration;
  data->stream = std::make_shared<Source>(std::move(description));
  return data;
}
} // namespace vecto::application
