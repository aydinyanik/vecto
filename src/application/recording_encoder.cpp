#include "video_codec.hpp"
#include "recording_input_io.hpp"
#include "recording_gpu_frame.hpp"
extern "C" {
#include <libavutil/hwcontext.h>
}
#include <algorithm>
#include <chrono>
#include <thread>

namespace vecto::application {
namespace {
RecordingResult encode_capture(NativeCapture& capture, const CaptureTarget* target, unsigned fps,
    const std::filesystem::path& path, std::stop_token stop,
    const std::function<void(const RecordingResult&)>& progress) {
  if (fps < 1 || fps > 60) throw std::runtime_error("Recording frame rate must be 1–60 fps");
  auto first = capture.grab();
  if (!first.width || !first.height || first.width > 4096 || first.height > 2160)
    throw std::runtime_error("Recording size must be within 4096 × 2160 pixels");
  VideoCodec video;
  video.output = true;
  const auto filename = media_path(path);
  video_check(avformat_alloc_output_context2(&video.format, nullptr, "webm", filename.c_str()), "Create take");
  bool gpu = bool(first.gpu);
  const auto open_encoder = [&] {
    const auto* encoder = avcodec_find_encoder_by_name(gpu ? "av1_vulkan" : "libaom-av1");
    if (!encoder) throw std::runtime_error("The deployed video runtime has no selected AV1 encoder");
    video.codec = avcodec_alloc_context3(encoder);
    if (!video.codec) throw std::bad_alloc();
    auto& codec = *video.codec;
    codec.width = static_cast<int>(first.width);
    codec.height = static_cast<int>(first.height);
    codec.pix_fmt = gpu ? AV_PIX_FMT_VULKAN : AV_PIX_FMT_YUV420P;
    codec.time_base = {1, 1000000};
    codec.framerate = {static_cast<int>(fps), 1};
    codec.thread_count = std::max(1u, std::thread::hardware_concurrency());
    codec.gop_size = static_cast<int>(fps);
    codec.max_b_frames = 0;
    codec.color_primaries = AVCOL_PRI_BT709;
    codec.color_trc = AVCOL_TRC_IEC61966_2_1;
    codec.colorspace = AVCOL_SPC_BT709;
    codec.color_range = AVCOL_RANGE_MPEG;
    codec.chroma_sample_location = gpu ? AVCHROMA_LOC_CENTER : AVCHROMA_LOC_LEFT;
    if (video.format->oformat->flags & AVFMT_GLOBALHEADER) codec.flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    AVDictionary* options{};
    if (gpu) {
      codec.hw_frames_ctx = av_buffer_ref(first.gpu->frame->hw_frames_ctx);
      if (!codec.hw_frames_ctx) throw std::bad_alloc();
      // 4K60: 40 Mbit/s target, 60 Mbit/s peak. Scale with pixel rate, with an
      // 8 Mbit/s floor for small UI captures. No B-frame reordering/extra latency.
      codec.bit_rate = std::clamp<std::int64_t>(std::int64_t(codec.width) * codec.height * fps * 8 / 100,
          8000000, 40000000);
      codec.rc_max_rate = codec.bit_rate * 3 / 2;
      codec.rc_buffer_size = int(codec.bit_rate * 2);
      av_dict_set(&options, "rc_mode", "vbr", 0);
      av_dict_set(&options, "async_depth", "2", 0);
    } else {
      av_dict_set(&options, "usage", "realtime", 0);
      av_dict_set(&options, "cpu-used", "8", 0);
      av_dict_set(&options, "crf", "32", 0);
      av_dict_set(&options, "lag-in-frames", "0", 0);
    }
    const int opened = avcodec_open2(&codec, encoder, &options);
    const bool unused = av_dict_count(options) != 0;
    av_dict_free(&options);
    video_check(opened, "Open realtime encoder");
    if (unused) throw std::runtime_error("Recording encoder did not accept its latency/rate-control options");
  };
  try {
    open_encoder();
  } catch (const std::exception& error) {
    if (!gpu || !capture.use_cpu(std::string("Vulkan AV1 unavailable: ") + error.what())) throw;
    avcodec_free_context(&video.codec);
    first = {};
    first = capture.grab();
    gpu = false;
    open_encoder();
  }
  auto& codec = *video.codec;
  auto* stream = avformat_new_stream(video.format, nullptr);
  if (!stream) throw std::bad_alloc();
  stream->time_base = codec.time_base; stream->avg_frame_rate = codec.framerate;
  video_check(avcodec_parameters_from_context(stream->codecpar, &codec), "Describe take");
  video_check(avio_open(&video.format->pb, filename.c_str(), AVIO_FLAG_WRITE), "Open take");
  video_check(avformat_write_header(video.format, nullptr), "Start take");
  if (!gpu) {
    video.frame->format = codec.pix_fmt; video.frame->width = codec.width; video.frame->height = codec.height;
    video_check(av_frame_get_buffer(video.frame, 32), "Allocate capture frame");
    video.scale = sws_getContext(codec.width, codec.height, AV_PIX_FMT_BGRA,
        codec.width, codec.height, codec.pix_fmt, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
    if (!video.scale) throw std::runtime_error("Cannot convert capture pixels");
    const auto* coefficients = sws_getCoefficients(SWS_CS_ITU709);
    video_check(sws_setColorspaceDetails(video.scale, coefficients, 1, coefficients, 0, 0, 1<<16, 1<<16), "Capture color conversion");
  }
  std::uint64_t encoded_bytes{};
  const auto drain = [&] {
    for (;;) {
      const int result = avcodec_receive_packet(&codec, video.packet);
      if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) break;
      video_check(result, "Encode capture");
      if (!video.packet->duration) video.packet->duration = 1000000 / fps;
      av_packet_rescale_ts(video.packet, codec.time_base, stream->time_base);
      video.packet->stream_index = stream->index;
      encoded_bytes += std::uint64_t(video.packet->size);
      video_check(av_interleaved_write_frame(video.format, video.packet), "Write capture");
      av_packet_unref(video.packet);
    }
  };
  using Clock = std::chrono::steady_clock;
  const auto submit = [&](const CaptureFrame& pixels, std::int64_t timestamp) {
    if (gpu) {
      if (!pixels.gpu) throw std::runtime_error("GPU capture transport changed; restart to use the reported CPU fallback");
      av_frame_unref(video.frame);
      video_check(av_frame_ref(video.frame, pixels.gpu->frame), "Retain recording GPU surface");
    } else {
      if (pixels.gpu) throw std::runtime_error("Capture transport changed during software encoding");
      video_check(av_frame_make_writable(video.frame), "Prepare capture pixels");
      const std::uint8_t* input[] = {pixels.bgra.data()};
      const int stride[] = {codec.width * 4};
      sws_scale(video.scale, input, stride, 0, codec.height, video.frame->data, video.frame->linesize);
    }
    video.frame->pts = timestamp;
    video.frame->duration = 1000000 / fps;
    video_check(avcodec_send_frame(&codec, video.frame), "Submit capture frame");
    drain();
  };
  // Encoders set up their session on the first frame (measured 43–50 ms for
  // Vulkan AV1 at 4K). Encode the already-captured first frame as frame 0
  // before the take's clock starts, so that set-up never costs a frame slot.
  // With two frames in flight, the GPU side of that set-up would otherwise be
  // waited on during the next frame's submission, so wait for it here.
  auto pixels = std::move(first);
  submit(pixels, 0);
  if (gpu) wait_recording_gpu_frame(*pixels.gpu);
  const auto start = Clock::now();
  RecordingResult result;
  result.take = core::make_uuid_v7();
  result.encoder = gpu ? "vulkan-av1" : "libaom-av1";
  result.wayland = capture.portal_input();
  result.width = pixels.width;
  result.height = pixels.height;
  capture.describe(result);
  capture.begin_input(path, result.take, start);
  auto inputs = target ? record_input(*target, input_path(path), result.take, start) : nullptr;
  const auto period = std::chrono::microseconds(1000000 / fps);
  // Frame 0 occupies the first slot; the loop starts at the second one.
  result.frames = 1;
  result.duration_seconds = 1. / fps;
  auto deadline = start + period;
  auto last_capture = pixels.captured_at;
  std::int64_t previous_timestamp = 0;
  const auto wait_for_deadline = [&] {
    while (!stop.stop_requested() && Clock::now() < deadline)
      std::this_thread::sleep_for(std::min(period, std::chrono::microseconds(5000)));
  };
  wait_for_deadline();
  while (!stop.stop_requested()) {
    if (inputs) inputs->check();
    capture.drain_input();
    capture.grab_into(pixels);
    if (pixels.width != unsigned(codec.width) || pixels.height != unsigned(codec.height))
      throw std::runtime_error("Recording target resized; the take has stopped");
    // A new portal frame and its cursor metadata share the acquisition timestamp.
    // Repeated undamaged frames occupy current wall-clock slots without inventing input.
    const auto acquired = pixels.captured_at != Clock::time_point{} && pixels.captured_at != last_capture
        ? pixels.captured_at : Clock::now();
    if (pixels.captured_at != Clock::time_point{} && pixels.captured_at == last_capture) ++result.duplicated_frames;
    last_capture = pixels.captured_at;
    const auto timestamp = std::max<std::int64_t>(previous_timestamp + 1,
        std::chrono::duration_cast<std::chrono::microseconds>(acquired - start).count());
    previous_timestamp = timestamp;
    submit(pixels, timestamp);
    ++result.frames; result.duration_seconds = (timestamp + 1000000 / fps) / 1000000.;
    deadline += period;
    if (Clock::now() > deadline + period) {
      const auto missed = (Clock::now() - deadline) / period;
      result.missed_frames += static_cast<std::uint64_t>(missed); deadline += missed * period;
    }
    result.bitrate = result.duration_seconds > 0 ? std::uint64_t(encoded_bytes * 8 / result.duration_seconds) : 0;
    if (progress) progress(result);
    wait_for_deadline();
  }
  result.input_records = inputs ? inputs->finish() : capture.finish_input();
  video_check(avcodec_send_frame(&codec, nullptr), "Flush capture"); drain();
  video_check(av_write_trailer(video.format), "Finalize capture");
  result.bitrate = result.duration_seconds > 0 ? std::uint64_t(encoded_bytes * 8 / result.duration_seconds) : 0;
  if (!result.frames) throw std::runtime_error("No video frames were recorded");
  return result;
}
} // namespace

RecordingResult record_video(const CaptureTarget& target, bool include_cursor, unsigned fps,
    const std::filesystem::path& path, std::stop_token stop,
    const std::function<void(const RecordingResult&)>& progress) {
  auto capture = open_capture(target, include_cursor);
  return encode_capture(*capture, &target, fps, path, stop, progress);
}

RecordingResult record_video(NativeCapture& capture, unsigned fps, const std::filesystem::path& path,
    std::stop_token stop, const std::function<void(const RecordingResult&)>& progress) {
  return encode_capture(capture, nullptr, fps, path, stop, progress);
}
} // namespace vecto::application
