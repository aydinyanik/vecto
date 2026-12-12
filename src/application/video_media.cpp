#include "video_codec.hpp"
#include "video_host_frame.hpp"
#include "video_analysis_frame.hpp"
#include "video_reverse_window.hpp"
#include "video_vulkan.hpp"
#include "recording_input_io.hpp"
#include "external_video_input.hpp"
#include "video_frame_memory.hpp"
#include "video_frame_memo.hpp"
#include "video_decode_route.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/application/video_media.hpp"
extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <vector>
#include <deque>
#include <functional>
#include <limits>
#include <mutex>
#include <thread>
#include <utility>
namespace vecto::application {
namespace {
using Sample = VideoFrameSample;
struct FrameDrop final { void operator()(AVFrame* frame) const { av_frame_free(&frame); } };
using Frame = std::unique_ptr<AVFrame, FrameDrop>;
// Bundled AV1 software decoding of 1080p gains little beyond four threads
// (measured 43/64/77/79/83 frames/s analysed for 1/2/3/4/6 threads).
constexpr unsigned kAnalysisDecodeThreads = 4;
// External H.264 1440x2560: a cache lane reaches 91/103 frames/s with 4/8 threads (four lanes 101/109,
// with less CPU and RSS at 4); an analysis reader 68/78 frames/s with 4/8.
constexpr unsigned kExternalLaneThreads = 4, kExternalAnalysisThreads = 8;
// More frame threads than 8 slow software decode and seeks (measured 2026-11-08: 4K VP9
// and CineForm decode 1.5x slower and seek up to 6x slower at 64 than at 8 threads).
const unsigned kSourceDecodeThreads = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
// Per-code linear light for 16-bit RGBA video samples; HLG yields scene light
// for the luminance-dependent OOTF applied per pixel.
const std::vector<float>& transfer_table(VideoTransfer transfer) {
  const auto build = [](float (*curve)(float)) {
    std::vector<float> table(65536);
    for (std::size_t code = 0; code < table.size(); ++code) table[code] = curve(float(code) / 65535.F);
    return table;
  };
  static const auto srgb = build(video_srgb_linear), pq = build(video_pq_linear), hlg = build(video_hlg_scene);
  return transfer == VideoTransfer::pq ? pq : transfer == VideoTransfer::hlg ? hlg : srgb;
}
// Downloads a hardware frame's 4:2:0 planes into RAM with the GPU-plane layout
// the renderer samples: 8-bit, or 16-bit samples aligned to the high bits.
std::shared_ptr<VideoHostFrame> host_video_frame(const AVFrame& frame,
    std::function<std::shared_ptr<const core::ImagePixels>()> software_decode) {
  Frame host(av_frame_alloc());
  if (!host) throw std::bad_alloc();
  video_check(av_hwframe_transfer_data(host.get(), &frame, 0), "Download video planes");
  auto result = video_host_planes(*host, frame, std::move(software_decode));
  if (!result) throw std::runtime_error("Unsupported video plane layout");
  return result;
}
class Decoder final {
 public:
  // host_planes: hardware frames are downloaded into RAM planes (playback-cache
  // lanes) instead of staying in GPU memory (live playback and export).
  // analysis: bundled-software SDR 4:2:0 frames become host planes carrying the
  // analyzer's exact luma instead of a managed half-float image.
  explicit Decoder(const std::filesystem::path& path, const std::filesystem::path& external, bool hardware = true,
      unsigned threads = std::max(1u, std::thread::hardware_concurrency()), std::stop_token stop = {}, unsigned max_side = 0,
      bool host_planes = false, bool analysis = false, bool all_cores = false)
      : path_(path), threads_(std::max(1u, threads)), max_side_(max_side), host_planes_(host_planes), analysis_(analysis) {
    const auto name = media_path(path);
    if (!external.empty()) {
      external_ = std::make_unique<ExternalVideoInput>(path, external, all_cores ? kExternalAllCores : threads_, stop, max_side_);
      external_->open(video_.format, 0, stop);
    } else {
      video_check(avformat_open_input(&video_.format, name.c_str(), nullptr, nullptr), "Open video");
      std::vector<AVDictionary*> options(video_.format->nb_streams);
      for (auto& option : options) av_dict_set_int(&option, "threads", threads_, 0);
      const auto metadata = avformat_find_stream_info(video_.format, options.data());
      for (auto& option : options) av_dict_free(&option);
      video_check(metadata, "Read video metadata");
    }
    stream_ = av_find_best_stream(video_.format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    video_check(stream_, "Find video stream");
    auto* stream = video_.format->streams[stream_];
    try { open_codec(hardware); } catch (...) { if (!hardware) throw; open_codec(false); }
    width = video_.codec->width; height = video_.codec->height;
    fps = external_ ? external_->fps() : av_q2d(av_guess_frame_rate(video_.format, stream, nullptr));
    duration = external_ ? external_->duration() : video_.format->duration / double(AV_TIME_BASE);
    timebase_ = av_q2d(stream->time_base);
    origin_ = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
    if (!width || !height || width > 4096 || height > 4096 || !std::isfinite(duration) || duration <= 0 ||
        !std::isfinite(fps) || fps <= 0 || fps > 240)
      throw std::runtime_error("Unsupported video dimensions, duration or frame rate");
  }
  Sample at(double seconds, std::stop_token stop = {}) {
    try { return decode_at(seconds, stop); }
    catch (...) {
      if (!video_.codec || !video_.codec->hw_device_ctx || stop.stop_requested()) throw;
      // Unsupported profiles, memory sharing or a lost device retain the same
      // timestamp selection and color-managed software path.
      current_.reset(); next_.reset(); previous_ = {}; open_codec(false);
      return decode_at(seconds, stop);
    }
  }
  unsigned width{}, height{};
  double duration{}, fps{};
  [[nodiscard]] bool hardware() const noexcept { return video_.codec && video_.codec->hw_device_ctx; }
  // Requests in decreasing time order reuse decoded spans (bundled codecs only).
  void reverse(std::size_t frames) { if (!reverse_) reverse_ = std::make_unique<VideoReverseWindow>(frames); }
  // A long-lived decoder between requests: its external process stops counting towards others' thread shares.
  void park(bool idle) { if (external_) external_->set_active(!idle); }
  bool rebalance{true};  // a sequential reader restarts at a keyframe when its CPU share changed twofold
  [[nodiscard]] std::uint64_t decoded() const noexcept { return decoded_; }
 private:
  void open_codec(bool hardware) {
    avcodec_free_context(&video_.codec);
    const auto* parameters = video_.format->streams[stream_]->codecpar;
    AVBufferRef* device{};
    software_planes_ = hardware; device = hardware && parameters->codec_id == AV_CODEC_ID_AV1 ? video_vulkan_device() : nullptr;
    const auto* codec = parameters->codec_id == AV_CODEC_ID_AV1
        ? avcodec_find_decoder_by_name(device ? "av1" : "libaom-av1") : avcodec_find_decoder(parameters->codec_id);
    if (!codec) { av_buffer_unref(&device); throw std::runtime_error(
        "This codec is not included in the bundled FFmpeg. Choose your own installation in Settings > Video, then relink or reopen the media."); }
    video_.codec = avcodec_alloc_context3(codec);
    if (!video_.codec) { av_buffer_unref(&device); throw std::bad_alloc(); }
    video_.codec->hw_device_ctx = device;
    if (device) video_.codec->get_format = [](AVCodecContext*, const AVPixelFormat* formats) {
      for (; *formats != AV_PIX_FMT_NONE; ++formats) if (*formats == AV_PIX_FMT_VULKAN) return *formats;
      return AV_PIX_FMT_NONE;
    };
    video_check(avcodec_parameters_to_context(video_.codec, parameters), "Read video format");
    video_.codec->thread_count = threads_;
    video_check(avcodec_open2(video_.codec, codec, nullptr), "Open video decoder");
  }
  Sample decode_at(double seconds, std::stop_token stop) {
    if (external_) external_->set_stop(stop);
    seconds = std::clamp(seconds, 0., std::max(0., duration - 0.000001));
    if (reverse_ && !reverse_->irregular())
      if (auto sample = reverse_at(seconds, stop)) return std::move(*sample);
    for (std::size_t i = 2; i-- > 0;) if (const AVFrame* next = i ? current_.get() : previous_[1].get(); previous_[i] && next && seconds + 0.000001 >= time(previous_[i].get()) && seconds + 0.000001 < time(next)) return convert(*previous_[i], next, seconds); // a retained preceding frame: no backward restart
    // A running process reads on unless a restart reaches the frame sooner, or its CPU share changed enough to restart at a keyframe it reaches.
    const auto key = rebalance && external_ && current_ ? external_->rebalance_keyframe(time(current_.get()), seconds) : std::nullopt;
    const bool restarted = (key && seek(*key, stop, true, true)) || ((!current_ || seconds < time(current_.get()) || (external_ ?
        external_->restart_faster(time(current_.get()), seconds) : seconds > time(current_.get()) + 1.)) && seek(seconds, stop));
    if (!current_) current_ = read_frame(stop);
    // A restart can begin after the requested frame (a held frame, a seek rounded onto the next keyframe): restart earlier.
    // A restart that began at the clip's first frame has nothing earlier to find.
    for (double back = 1. / fps; restarted && !external_->from_start() && (!current_ || time(current_.get()) > seconds + 0.000001); back *= 2) {
      seek(std::max(0., seconds - back), stop, true); current_ = read_frame(stop);
    }
    if (!current_) throw std::runtime_error("Video has no decodable frame at the requested time");
    for (;;) {
      if (!next_ && !eof_) next_ = read_frame(stop);
      if (!next_ || time(next_.get()) > seconds + 0.000001) break;
      previous_[0] = std::move(previous_[1]); previous_[1] = current_->hw_frames_ctx ? nullptr : std::move(current_); current_ = std::move(next_);
    }
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    return convert(*current_, next_.get(), seconds);
  }
  // Backward analysis: a request before every retained frame decodes the span
  // from the preceding keyframe once (the ordinary path's seek and frames); later
  // requests in decreasing order convert retained frames. Null: ordinary path.
  std::optional<Sample> reverse_at(double seconds, std::stop_token stop) {
    if (auto match = reverse_->find(seconds)) return convert(*match->frame, match->next, seconds);
    if (!reverse_->empty() && seconds + 0.000001 >= reverse_->front_time()) return {};
    seek(seconds, stop, true); // leaves no current frame: ordinary requests seek again
    reverse_->begin_span();
    for (;;) {
      auto frame = read_frame(stop);
      if (!frame) { reverse_->end_span(true); break; }
      const auto at = time(frame.get());
      reverse_->push(frame.release(), at);
      if (at > seconds + 0.000001) { reverse_->end_span(false); break; } // the requested frame's successor
    }
    if (auto match = reverse_->find(seconds)) return convert(*match->frame, match->next, seconds);
    return {};
  }
  bool seek(double seconds, std::stop_token stop, bool keyframe = false, bool at_keyframe = false) { // true: a process restarted
    const auto timestamp = origin_ + static_cast<std::int64_t>(std::floor(seconds / timebase_));
    // Only a process that has sent nothing since it began at the first frame can serve 0 without restarting.
    const bool restart = external_ && (current_ || seconds > 0. || keyframe || !external_->fresh());
    if (external_) {
      // NUT retains source timestamps. Seek by restarting the lane's process at
      // a preceding keyframe, then select frames using the ordinary PTS path.
      if (restart) {
        current_.reset(); next_.reset(); previous_ = {};  // nothing of the old stream survives a failed start
        external_->open(video_.format, seconds + origin_ * timebase_, stop, keyframe, at_keyframe);
        stream_ = av_find_best_stream(video_.format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        video_check(stream_, "Find external video stream");
        open_codec(false);
      }
    } else video_check(av_seek_frame(video_.format, stream_, timestamp, AVSEEK_FLAG_BACKWARD), "Seek video");
    avcodec_flush_buffers(video_.codec); current_.reset(); next_.reset(); previous_ = {}; flushing_ = false; eof_ = false;
    return restart;
  }
  // The exact sample when `frame` is chosen for `seconds` and `next` follows it
  // (null at the end of the stream).
  Sample convert(const AVFrame& frame, const AVFrame* next, double seconds) {
    const auto* chosen = &frame;
    if (chosen->width != static_cast<int>(width) || chosen->height != static_cast<int>(height))
      throw std::runtime_error("Video frame dimensions changed during playback");
    const double begin = std::min(time(chosen), seconds);
    const double end = next ? time(next) : std::numeric_limits<double>::infinity();
    const auto stamp = [&](core::ImagePixels& pixels) {
      assert_video_frame_written(pixels);  // reused frame storage keeps old pixels: every path writes all
      pixels.frame_begin = time(chosen); pixels.frame_end = next ? end : pixels.frame_begin;
      const auto analysis_end = next ? end : std::max(duration, time(chosen) + 1. / fps);
      const auto base = video_.format->streams[stream_]->time_base;
      const auto first = chosen->best_effort_timestamp - origin_;
      const auto last = next ? next->best_effort_timestamp - origin_ :
          std::max(first + 1, static_cast<std::int64_t>(std::llround(analysis_end / timebase_)));
      pixels.source_frame = core::SourceFrameId{first, last, base.num, base.den, stream_};
      const auto aspect = av_guess_sample_aspect_ratio(video_.format, video_.format->streams[stream_], const_cast<AVFrame*>(chosen));
      if (aspect.num > 0 && aspect.den > 0) { pixels.pixel_aspect_num = aspect.num; pixels.pixel_aspect_den = aspect.den; }
    };
    if (chosen->format == AV_PIX_FMT_VULKAN) {
      const auto software = [path = path_, seconds] { return Decoder(path, {}, false).at(seconds).pixels; };
      if (host_planes_) {
        auto external = host_video_frame(*chosen, software);
        auto interpretation = external->color.interpretation();
        auto [pixels, accounting] = allocate_video_frame(width, height, std::move(external));
        pixels->interpretation = std::move(interpretation);
        stamp(*pixels);
        return {begin, end, std::move(pixels), std::move(accounting)};
      }
      auto external = copy_video_vulkan_frame(*chosen, software);
      auto interpretation = external->color.interpretation();
      auto [pixels, accounting] = allocate_video_frame(width, height, std::move(external));
      pixels->interpretation = std::move(interpretation);
      stamp(*pixels);
      return {begin, end, std::move(pixels), std::move(accounting)};
    }
    if ((analysis_ || software_planes_) && !external_ && !max_side_) {
      if (auto external = video_host_planes(*chosen, *chosen, [path = path_, seconds] { return Decoder(path, {}, false).at(seconds).pixels; });
          external && (analysis_ ? bool(external->luma = luma_.convert(*external)) : external->color.bit_depth == 8 && !external->color.hdr())) {
        auto interpretation = external->color.interpretation();
        auto [pixels, accounting] = allocate_video_frame(width, height, std::move(external));
        pixels->interpretation = std::move(interpretation);
        stamp(*pixels);
        return {begin, end, std::move(pixels), std::move(accounting)};
      }
    }
    const auto* layout = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(chosen->format));
    const auto encoding = video_color(*chosen, layout ? unsigned(layout->comp[0].depth) : 8U);
    // 8-bit SDR converts through RGBA; deeper or HDR sources keep 16-bit codes.
    const bool deep = encoding.bit_depth > 8 || encoding.hdr();
    // Inspectors need a small CPU image, not a full-resolution linear-float frame.
    // Resize in the existing YUV conversion before allocations and color management.
    const auto scale = max_side_ ? std::min(1., double(max_side_) / std::max(width, height)) : 1.;
    const auto output_width = std::max(1u, static_cast<unsigned>(std::lround(width * scale)));
    const auto output_height = std::max(1u, static_cast<unsigned>(std::lround(height * scale)));
    auto [pixels, accounting] = allocate_video_frame(output_width, output_height);
    pixels->source_width = width; pixels->source_height = height;
    pixels->interpretation = encoding.interpretation();
    // External SDR RGBA arrives at its output size: exact per-channel tables replace the processor.
    if (external_ && chosen->format == AV_PIX_FMT_RGBA && !deep && output_width == width && output_height == height &&
        external_rgba_to_working(chosen->data[0], chosen->linesize[0], width, height, pixels->half_rgba.data())) {
      stamp(*pixels); return {begin, end, std::move(pixels), std::move(accounting)};
    }
    // swscale's vector writers pass the end of the last row when the width is not
    // a multiple of their block (20 bytes at 3771 wide): keep spare room after it.
    constexpr std::size_t kSwscaleSlack = 256;
    std::vector<std::uint8_t> rgba(deep ? 0 : std::size_t(output_width) * output_height * 4 + kSwscaleSlack);
    std::vector<std::uint16_t> rgba64(deep ? std::size_t(output_width) * output_height * 4 + kSwscaleSlack : 0);
    video_.scale = sws_getCachedContext(video_.scale, width, height, static_cast<AVPixelFormat>(chosen->format),
        output_width, output_height, deep ? AV_PIX_FMT_RGBA64 : AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!video_.scale) throw std::runtime_error("Cannot convert video pixels");
    // The same matrices as the Vulkan conversion; unknown tags keep BT.709.
    const auto* coefficients = sws_getCoefficients(chosen->colorspace == AVCOL_SPC_BT2020_NCL ? SWS_CS_BT2020 :
        chosen->colorspace == AVCOL_SPC_BT470BG || chosen->colorspace == AVCOL_SPC_SMPTE170M ? SWS_CS_ITU601 : SWS_CS_ITU709);
    video_check(sws_setColorspaceDetails(video_.scale, coefficients, chosen->color_range == AVCOL_RANGE_JPEG,
        coefficients, 1, 0, 1<<16, 1<<16), "Video color conversion");
    std::uint8_t* data[] = {deep ? reinterpret_cast<std::uint8_t*>(rgba64.data()) : rgba.data()};
    const int strides[] = {int(output_width) * (deep ? 8 : 4)};
    sws_scale(video_.scale, chosen->data, chosen->linesize, 0, height, data, strides);
    if (!deep && external_rgba_to_working(rgba.data(), strides[0], output_width, output_height, pixels->half_rgba.data()))
      { stamp(*pixels); return {begin, end, std::move(pixels), std::move(accounting)}; }
    const auto code = [&](std::size_t index) { return deep ? rgba64[index] / 65535.f : rgba[index] / 255.f; };
    if (encoding.hdr()) {
      const auto& curve = transfer_table(encoding.transfer);
      const auto gamut = video_gamut(encoding);
      for (std::size_t i = 0; i < pixels->half_rgba.size(); ++i) {
        std::array<float, 3> light{curve[rgba64[i * 4]], curve[rgba64[i * 4 + 1]], curve[rgba64[i * 4 + 2]]};
        if (encoding.transfer == VideoTransfer::hlg) {
          const auto gain = video_hlg_gain(encoding, light);
          for (auto& channel : light) channel *= gain;
        }
        const auto* m = gamut.m;
        const float alpha = code(i * 4 + 3);
        const color::Pixel working{
            (m[0] * light[0] + m[1] * light[1] + m[2] * light[2]) * alpha,
            (m[3] * light[0] + m[4] * light[1] + m[5] * light[2]) * alpha,
            (m[6] * light[0] + m[7] * light[1] + m[8] * light[2]) * alpha,
            alpha};
        pixels->half_rgba[i] = core::float_to_half_pixel(working);
      }
      stamp(*pixels);
      return {begin, end, std::move(pixels), std::move(accounting)};
    }
    // Convert to working space in bounded chunks straight into half storage.
    std::vector<color::Pixel> chunk(std::min<std::size_t>(pixels->half_rgba.size(), 65536));
    for (std::size_t first = 0; first < pixels->half_rgba.size(); first += chunk.size()) {
      const auto count = std::min(chunk.size(), pixels->half_rgba.size() - first);
      for (std::size_t i = 0; i < count; ++i)
        for (unsigned c = 0; c < 4; ++c) chunk[i][c] = code((first + i) * 4 + c);
      to_working_.apply(std::span(chunk.data(), count));
      for (std::size_t i = 0; i < count; ++i) {
        const float alpha = chunk[i][3];
        for (unsigned c = 0; c < 3; ++c) {
          chunk[i][c] *= alpha;
        }
        pixels->half_rgba[first + i] = core::float_to_half_pixel(chunk[i]);
      }
    }
    stamp(*pixels);
    return {begin, end, std::move(pixels), std::move(accounting)};
  }
  double time(const AVFrame* frame) const { return (frame->best_effort_timestamp - origin_) * timebase_; }
  Frame read_frame(std::stop_token stop) {
    while (!stop.stop_requested()) {
      const int result = avcodec_receive_frame(video_.codec, video_.frame);
      if (result == 0) {
        Frame frame(av_frame_clone(video_.frame));
        if (!frame) throw std::bad_alloc();
        ++decoded_;
        return frame;
      }
      if (result == AVERROR_EOF) { eof_ = true; return {}; }
      if (result != AVERROR(EAGAIN)) video_check(result, "Read decoded frame");
      if (flushing_) throw std::runtime_error("Video decoder did not finish flushing");
      const int read = external_ ? external_->read(video_.format, video_.packet) : av_read_frame(video_.format, video_.packet);
      if (read < 0) {
        if (read != AVERROR_EOF) video_check(read, "Read video");
        flushing_ = true; video_check(avcodec_send_packet(video_.codec, nullptr), "Flush decoder");
      } else {
        if (video_.packet->stream_index == stream_)
          video_check(avcodec_send_packet(video_.codec, video_.packet), "Decode video");
        av_packet_unref(video_.packet);
      }
    }
    throw std::runtime_error("Cancelled");
  }
  std::unique_ptr<ExternalVideoInput> external_;
  VideoCodec video_;
  color::Processor to_working_{color::Direction::srgb_to_working};
  std::filesystem::path path_;
  unsigned threads_{}, max_side_{};
  bool host_planes_{}, analysis_{}, software_planes_{}; // The display can upload SDR planes; CPU fallback stays managed.
  VideoAnalysisLuma luma_;
  std::unique_ptr<VideoReverseWindow> reverse_;
  std::uint64_t decoded_{};
  Frame current_, next_; std::array<Frame, 2> previous_; // previous_: software frames just behind current_ (oldest first)
  bool flushing_{}, eof_{};
  int stream_{};
  std::int64_t origin_{};
  double timebase_{};
};
// Cache lanes keep codec state, but immutable completed images belong to the
// playback ledger. Two retained slots (covered by the lane's two-frame scratch
// allowance) coalesce 30 -> 60 fps holds and let retime alternate between a frame
// pair without seeking the codec backward on every output frame.
class CacheReader final : public core::VideoFrameReader, public VideoDecodeStatistics {
 public:
  CacheReader(std::filesystem::path path, std::filesystem::path executable, bool hardware,
      std::shared_ptr<void> lease, std::shared_ptr<void> scratch, std::stop_token stop = {}, unsigned max_side = 0,
      std::shared_ptr<std::atomic<bool>> software_only = {}, unsigned analysis_threads = 0)
      : path_(std::move(path)), executable_(std::move(executable)), hardware_(hardware), analysis_threads_(analysis_threads), lease_(std::move(lease)), scratch_(std::move(scratch)), stop_(stop), max_side_(max_side),
        software_only_(std::move(software_only)) {}
  std::shared_ptr<const core::ImagePixels> frame(double seconds) override {
    if (auto pixels = memo_.find(seconds)) return pixels;
    // Cache jobs already own CPU slots; an external lane's process leases threads from the
    // process CPU budget. The single interactive preview lane has a bounded decode
    // budget, independent of the document cache lanes. Analysis lanes lease CPUs for codec threads.
    const auto threads = analysis_threads_ ? analysis_threads_ : max_side_ ? std::clamp(std::thread::hardware_concurrency(), 1u, 4u) : executable_.empty() ? 1u : kExternalLaneThreads;
    // A source whose hardware frames already fell back opens later lanes in
    // software directly instead of decoding each lane's GOP twice.
    const bool hardware = hardware_ && !(software_only_ && *software_only_);
    // Cache lanes keep decoded frames in RAM: scenes waiting to be rendered
    // must not fill the GPU budget that rendered frames need.
    if (!decoder_) {
      decoder_ = std::make_unique<Decoder>(path_, executable_, hardware, threads, stop_, max_side_, !max_side_, analysis_threads_ != 0);
      if (reverse_) decoder_->reverse(*reverse_);
    } else decoder_->park(false);  // a lane's next job wakes it (CpuBudget::end_job parked it)
    auto sample = decoder_->at(seconds, stop_);
    if (hardware && software_only_ && !decoder_->hardware()) *software_only_ = true;
    return memo_.store(std::move(sample));
  }
  void reverse(std::size_t frames) { reverse_ = frames; }
  std::uint64_t decoded_frames() const noexcept override { return decoder_ ? decoder_->decoded() : 0; }
 private:
  std::optional<std::size_t> reverse_;
  std::filesystem::path path_, executable_;
  bool hardware_{};
  unsigned analysis_threads_{};
  std::shared_ptr<void> lease_, scratch_;
  std::unique_ptr<Decoder> decoder_;
  std::stop_token stop_;
  unsigned max_side_{};
  std::shared_ptr<std::atomic<bool>> software_only_;
  VideoFrameMemo memo_;
};
std::atomic<std::size_t> job_reader_bytes{};
class Source;
// Every open clip, so an exhausted frame budget can reach their retained preview frames.
struct SourceRegistry final {
  std::mutex mutex;
  std::vector<Source*> sources;
};
SourceRegistry& source_registry() {
  static auto* registry = new SourceRegistry;  // never destroyed: clips can outlive static destruction
  return *registry;
}
void reclaim_idle_source_frames();
class Source final : public core::VideoFrameSource {
 public:
  core::SourceImageDomain domain_;
  std::optional<core::SourceImageDomain> analysis_domain() const override { return domain_; }
  Source(std::filesystem::path path, std::filesystem::path executable, double duration, Sample first, bool hardware = true)
      : path_(std::move(path)), executable_(std::move(executable)), duration_(duration), hardware_(hardware && executable_.empty()) {
    if (first.pixels) {
      // Bound concurrent codec scratch conservatively even if hardware decoding
      // falls back to software. This allowance also enters the shared RAM ledger.
      domain_ = core::tracking_image_domain(*first.pixels);
      reader_bytes_ = std::size_t(first.pixels->width) * first.pixels->height * sizeof(std::array<float, 4>) * 2;
      cache_.push_back(std::move(first));
    }
    worker_ = std::jthread([this](std::stop_token stop) {
      const auto open = [&] {
        auto decoder = std::make_unique<Decoder>(path_, executable_, hardware_, kSourceDecodeThreads, stop);
        decoder->rebalance = false;
        return decoder;
      };
      try {
        auto decoder = open();
        for (unsigned failures{}; !stop.stop_requested();) {
          double requested;
          {
            if (decoder) decoder->park(true);
            std::unique_lock lock(mutex_);
            // Back off before a failed decoder's replacement (0.5 s doubling to 32 s): no process respawns per request.
            if (failures) wake_.wait_for(lock, stop, std::chrono::milliseconds(250 << std::min(failures, 7u)), [] { return false; });
            if (!wake_.wait(lock, stop, [this] { return !requests_.empty(); })) break;
            requested = requests_.front(); requests_.pop_front(); decoding_ = requested;
          }
          Sample sample;
          try {
            if (!decoder) decoder = open();
            decoder->park(false); sample = decoder->at(requested, stop);
          } catch (const std::exception& error) {
            // A failed request (an external process that timed out or ended) reports its status and the next
            // request starts a new decoder and process; the preview does not stay broken.
            if (stop.stop_requested()) break;
            decoder.reset(); ++failures;
            std::lock_guard lock(mutex_); decoding_.reset(); error_ = error.what(); ++revision_;
            continue;
          }
          std::lock_guard lock(mutex_);
          decoding_.reset();
          if (std::exchange(failures, 0)) { error_.clear(); ++revision_; }
          std::erase_if(requests_, [&](double time) { return sample.contains(time); });
          // Discontinuous seeks supersede old work. Nearby advancing playback
          // keeps completed previews instead of starving when decode runs late.
          // A sample the current frame still wants (e.g. retime's pair) is kept.
          const bool wanted = std::ranges::any_of(wanted_, [&](double time) { return sample.contains(time); });
          if (!wanted && !sample.contains(latest_) &&
              (latest_ < sample.begin || latest_ - sample.begin > 0.25 ||
               std::ranges::any_of(cache_, [this](const auto& cached) { return cached.contains(latest_); }))) continue;
          if (std::ranges::any_of(cache_, [&](const auto& cached) { return cached.contains(requested); })) continue;
          const auto bytes = core::image_pixel_bytes(*sample.pixels);
          // Two slots minimum (retime pair); four keep Video Denoise's previous/current/next.
          const auto slots = std::max<std::size_t>(2, std::min<std::size_t>(4, (128ULL*1024*1024)/bytes));
          while (cache_.size() >= slots) cache_.pop_front();
          cache_.push_back(std::move(sample)); ++revision_;
        }
      } catch (const std::exception& error) {  // the source cannot be opened at all
        if (!stop.stop_requested()) { std::lock_guard lock(mutex_); error_ = error.what(); broken_ = true; ++revision_; }
      }
    });
    set_idle_video_frame_reclaimer(reclaim_idle_source_frames);
    auto& registry = source_registry();
    const std::lock_guard registered(registry.mutex);
    registry.sources.push_back(this);
  }
  ~Source() override {
    {
      auto& registry = source_registry();
      const std::lock_guard registered(registry.mutex);
      std::erase(registry.sources, this);
    }
    worker_.request_stop(); wake_.notify_all();
  }
  void request_exact(double time) override {
    time = std::clamp(time, 0., std::max(0., duration_ - 0.000001));
    std::lock_guard lock(exact_mutex_);
    expire_exact();
    const auto covers = [time](const auto& entry) { return entry.sample.contains(time); };
    if (exact_refused_ || std::ranges::any_of(exact_held_, covers) || std::ranges::any_of(exact_failed_, covers) ||
        std::ranges::find(exact_requests_, time) != exact_requests_.end()) return;
    exact_requests_.push_back(time);
    if (!exact_worker_.joinable())
      exact_worker_ = std::jthread([this](std::stop_token stop) { decode_exact(stop); });
    exact_wake_.notify_all();
  }
  // Keeps the newest retained preview frame; the rest decode again if asked for. Never waits:
  // the caller is allocating a frame, possibly on this source's own worker.
  void release_idle_frames() {
    const std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock) return;
    while (cache_.size() > 1) cache_.pop_front();
  }
  bool supports_parallel_cache() const noexcept override { return reader_bytes_ != 0; }
  std::shared_ptr<core::VideoFrameReader> make_cache_reader() const override {
    return make_reader(hardware_);
  }
  // Bundled software decoding keeps analysis exact and independent of the GPU
  // (hardware AV1 chroma can differ by a few codes). SDR frames carry the
  // analyzer's luma; the codec's threads beyond the caller's own run on a CPU lease.
  std::shared_ptr<core::VideoFrameReader> make_analysis_reader(std::stop_token stop) const override { return analysis_reader(stop, false); }
  std::shared_ptr<core::VideoFrameReader> make_reverse_analysis_reader(std::stop_token stop, std::size_t frames) const override {
    auto reader = analysis_reader(stop, false);
    if (reader) static_cast<CacheReader&>(*reader).reverse(frames);
    return reader;
  }
  std::shared_ptr<core::VideoFrameReader> make_job_reader(std::stop_token stop, std::optional<std::size_t> reverse_frames) const override {
    auto reader = analysis_reader(stop, true);
    if (reader && reverse_frames) static_cast<CacheReader&>(*reader).reverse(*reverse_frames);
    return reader;
  }
  std::shared_ptr<core::VideoFrameReader> analysis_reader(std::stop_token stop, bool job) const {
    // Bundled codec threads run in this process on CPUs leased from the process CPU budget. An external process
    // takes its threads from the same budget when it starts (its fair share among the external processes, of the
    // cores free then), so it leases nothing here: a second lease would charge the same work twice.
    auto cpus = executable_.empty() ? core::PlaybackCache::instance().reserve_cpus(kAnalysisDecodeThreads - 1) : core::PlaybackCpuLease{};
    return make_reader(false, stop, 0, executable_.empty() ? 1 + cpus.count : kExternalAnalysisThreads, std::move(cpus.lifetime), job);
  }
  std::shared_ptr<core::VideoFrameReader> make_preview_reader(std::stop_token stop, unsigned max_side) const override {
    return make_reader(false, stop, std::clamp(max_side, 1u, 720u));
  }
  std::shared_ptr<core::VideoFrameReader> make_reader(bool hardware, std::stop_token stop = {}, unsigned max_side = 0,
      unsigned analysis_threads = 0, std::shared_ptr<void> cpus = {}, bool job = false) const {
    constexpr std::size_t budget = 512ULL << 20;
    if (!reader_bytes_) return {};
    // Optional readers (playback cache lanes, previews, evaluation-driven analysis such as an Optical
    // Flow Field's lanes) share this source's codec budget and keep RAM headroom. The budget is per
    // source because a lane opens one reader per clip in the document, used or not: a process-wide
    // budget let an 8-clip 1080p montage open one lane. The shared RAM ledger bounds the total: opening one must leave
    // room for an F32 result instead of evicting completed frames. A job the user started
    // (make_job_reader: tracking, Surface Track, Camera Track) never competes with them: its readers
    // draw on their own budget (at least one Surface Track run's two readers, however large the frame)
    // and their scratch reservation evicts completed cache frames instead of refusing, so lanes filling
    // the cache right after a document opens never refuse the user's first run (TRACK-003 T3a-2,
    // review M3). Every reader counts towards the optional readers' budget.
    auto& cache = core::PlaybackCache::instance();
    const auto memory = cache.metrics();
    if (!job && memory.ram_limit - std::min(memory.ram, memory.ram_limit) < reader_bytes_ + reader_bytes_ / 2) return {};
    const auto admit = [this](std::atomic<std::size_t>& used, std::size_t limit) {
      auto value = used.load();
      do { if (reader_bytes_ > limit - std::min(limit, value)) return false; }
      while (!used.compare_exchange_weak(value, value + reader_bytes_));
      return true;
    };
    if (!admit(job ? job_reader_bytes : *reader_use_, job ? std::max(budget, 2 * reader_bytes_) : budget)) return {};
    if (job) reader_use_->fetch_add(reader_bytes_);
    auto lease = std::shared_ptr<void>(nullptr, [bytes = reader_bytes_, job, use = reader_use_, cpus = std::move(cpus)](void*) {
      use->fetch_sub(bytes);
      if (job) job_reader_bytes.fetch_sub(bytes);
    });
    auto scratch = cache.reserve(reader_bytes_);
    if (!scratch) return {};
    return std::make_shared<CacheReader>(path_, executable_, hardware, std::move(lease), std::move(scratch), stop, max_side, software_only_, analysis_threads);
  }
  std::shared_ptr<const core::ImagePixels> frame(double time, bool wait, bool* exact = nullptr) override {
    if (!hardware_) return render_frame(time, wait, exact);
    // CPU-only review/thumbnails retain their asynchronous decode contract;
    // asking for a review frame must not trigger a UI-thread software decode.
    auto cpu = cpu_source_.load();
    if (!cpu) {
      auto created = std::make_shared<Source>(path_, executable_, duration_, Sample{}, false);
      if (cpu_source_.compare_exchange_strong(cpu, created)) cpu = std::move(created);
    }
    return cpu->render_frame(time, wait, exact);
  }
  std::shared_ptr<const core::ImagePixels> render_frame(double time, bool wait, bool* exact = nullptr,
                                                     std::stop_token stop = {}) override {
    if (exact) *exact = true;
    time = std::clamp(time, 0., std::max(0., duration_ - 0.000001));
    if (!wait) if (auto held = held_exact(time)) return held;
    {
      std::lock_guard lock(mutex_);
      for (const auto& sample : cache_) if (sample.contains(time)) {
        if (!wait) {
          latest_ = time; displayed_ = sample.pixels; want(time);
          std::erase_if(requests_, [&](double request) { return sample.contains(request); });
        }
        return sample.pixels;
      }
      if (!wait) {
        if (exact) *exact = false;
        latest_ = time; want(time);
        // Up to two outstanding requests, decoded in order: retime asks for a
        // frame pair, and the earlier frame first avoids a backward seek.
        if (!broken_ && !(decoding_ && *decoding_ == time) && std::ranges::find(requests_, time) == requests_.end()) {
          requests_.push_back(time);
          if (requests_.size() > 2) requests_.pop_front();
          wake_.notify_all();
        }
        // Advancing playback may run just ahead of decode. Present the nearest
        // completed sample, while keeping discontinuous seeks visually stable.
        const Sample* nearest{};
        for (const auto& sample : cache_)
          if (time >= sample.begin && time - sample.begin <= 0.25 && (!nearest || sample.begin > nearest->begin)) nearest = &sample;
        if (nearest) displayed_ = nearest->pixels;
        // Publishing an empty image here flashes the missing-media cross.
        return displayed_ ? displayed_ : cache_.empty() ? nullptr : cache_.front().pixels;
      }
    }
    // Final rendering has a separate decoder and never races a UI seek or returns
    // the last displayed sample. It is serialized and bounded to one output frame.
    std::lock_guard final_lock(final_mutex_);
    if (auto pixels = final_memo_.find(time)) return pixels;
    if (!final_decoder_) final_decoder_ = std::make_unique<Decoder>(path_, executable_, hardware_,
        kSourceDecodeThreads, std::stop_token{}, 0, false, false, true);
    const std::shared_ptr<void> active(nullptr, [&](void*) { if (final_decoder_) final_decoder_->park(true); });
    final_decoder_->park(false);
    try {
      return final_memo_.store(final_decoder_->at(time, stop));
    } catch (const core::VideoFrameBudgetExhausted&) {
      throw;  // a shortage of frame memory: the decoder is healthy
    } catch (const std::exception&) {
      // Reported to this render, while the next one opens a new decoder: a decoder that lost
      // its external process must not fail every later render of this source until reopen.
      final_decoder_.reset();
      throw;
    }
  }
  void adopt(const std::shared_ptr<const core::ImagePixels>& pixels) override {
    if (!pixels || !(pixels->frame_end > pixels->frame_begin)) return;
    std::lock_guard lock(mutex_);
    displayed_ = pixels;
    if (std::ranges::any_of(cache_, [&](const auto& cached) { return cached.contains(pixels->frame_begin); })) return;
    const auto bytes = std::max<std::size_t>(1, core::image_pixel_bytes(*pixels));
    const auto slots = std::max<std::size_t>(2, std::min<std::size_t>(4, (128ULL*1024*1024)/bytes));
    while (cache_.size() >= slots) cache_.pop_front();
    cache_.push_back(Sample{pixels->frame_begin, pixels->frame_end, pixels, {}});
    ++revision_;
  }
  std::shared_ptr<const core::VideoCadence> cadence(bool wait, std::stop_token stop) override {
    static const auto pending = std::make_shared<const core::VideoCadence>();
    std::unique_lock lock(cadence_mutex_);
    if (!cadence_worker_.joinable() && !cadence_)
      cadence_worker_ = std::jthread([this](std::stop_token stop) {
        auto result = analyze_cadence(stop);
        std::lock_guard done(cadence_mutex_);
        cadence_ = std::move(result); ++revision_; cadence_ready_.notify_all();
      });
    if (wait) (void)cadence_ready_.wait(lock, stop, [this] { return cadence_ != nullptr; });
    return cadence_ ? cadence_ : pending;
  }
  std::uint64_t revision() const noexcept override {
    const auto cpu = cpu_source_.load(); return revision_.load() + (cpu ? cpu->revision() : 0);
  }
  std::string error() const override {
    if (auto cpu = cpu_source_.load()) if (auto error = cpu->error(); !error.empty()) return error;
    std::lock_guard lock(mutex_); return error_;
  }
 private:
  // Exact frames a temporal capture asked for (request_exact), decoded by the final decoder in
  // the background. Each is charged to the shared RAM ledger and held until unread for 10 s. A
  // full ledger or the frame limit refuses further requests instead of evicting, and failed
  // times are not retried, so a range larger than the allowance never decodes in a loop.
  struct HeldExact final {
    Sample sample;
    std::chrono::steady_clock::time_point used;
  };
  static constexpr std::size_t kExactFrameLimit = 128;
  static constexpr auto kExactHold = std::chrono::seconds(10);
  // exact_mutex_ held.
  void expire_exact() {
    const auto now = std::chrono::steady_clock::now();
    const auto stale = [now](const HeldExact& entry) { return now - entry.used > kExactHold; };
    const auto before = exact_held_.size() + exact_failed_.size();
    std::erase_if(exact_held_, stale);
    std::erase_if(exact_failed_, stale);
    if (exact_held_.size() + exact_failed_.size() != before) exact_refused_ = false;
  }
  std::shared_ptr<const core::ImagePixels> held_exact(double time) {
    std::lock_guard lock(exact_mutex_);
    for (auto& entry : exact_held_)
      if (entry.sample.contains(time)) {
        entry.used = std::chrono::steady_clock::now();
        return entry.sample.pixels;
      }
    return {};
  }
  void decode_exact(std::stop_token stop) {
    std::unique_lock lock(exact_mutex_);
    for (;;) {
      if (!exact_wake_.wait(lock, stop, [this] { return !exact_requests_.empty(); })) return;
      const double time = exact_requests_.front();
      lock.unlock();
      std::shared_ptr<const core::ImagePixels> pixels;
      try {
        pixels = render_frame(time, true, nullptr, stop);
      } catch (const std::exception&) {
      }
      lock.lock();
      if (stop.stop_requested()) return;
      std::erase(exact_requests_, time);
      const auto now = std::chrono::steady_clock::now();
      if (!pixels || !(pixels->frame_end > pixels->frame_begin)) {
        exact_failed_.push_back({Sample{time, time + 0.000002, {}, {}}, now});
      } else if (!std::ranges::any_of(exact_held_, [&](const auto& entry) { return entry.sample.contains(time); })) {
        auto accounting = exact_held_.size() < kExactFrameLimit
            ? core::PlaybackCache::instance().reserve(std::max<std::size_t>(1, core::image_pixel_bytes(*pixels)))
            : nullptr;
        if (accounting) {
          exact_held_.push_back({Sample{pixels->frame_begin, pixels->frame_end, pixels, std::move(accounting)}, now});
        } else {
          exact_refused_ = true;
          exact_requests_.clear();
        }
      }
      // The requested frames arrived: captures still on provisional frames retry.
      if (exact_requests_.empty()) ++revision_;
    }
  }
  std::mutex exact_mutex_;
  std::condition_variable_any exact_wake_;
  std::deque<double> exact_requests_;
  std::vector<HeldExact> exact_held_, exact_failed_;
  bool exact_refused_{};
  std::filesystem::path path_, executable_;
  double duration_{};
  std::size_t reader_bytes_{};
  bool hardware_{};
  std::shared_ptr<std::atomic<bool>> software_only_{std::make_shared<std::atomic<bool>>(false)};
  std::atomic<std::shared_ptr<Source>> cpu_source_;
  mutable std::mutex mutex_;
  std::mutex final_mutex_;
  std::condition_variable_any wake_;
  std::optional<double> decoding_;
  std::deque<double> requests_;
  std::array<double, 2> wanted_{-1, -1};  // the two most recent interactive requests
  void want(double time) { if (wanted_[1] != time) { wanted_[0] = wanted_[1]; wanted_[1] = time; } }
  double latest_{};
  std::deque<Sample> cache_;
  const std::shared_ptr<std::atomic<std::size_t>> reader_use_ = std::make_shared<std::atomic<std::size_t>>(0);  // outlived by leases
  std::shared_ptr<const core::ImagePixels> displayed_;
  std::string error_;
  bool broken_{};
  std::atomic<std::uint64_t> revision_{1};
  std::unique_ptr<Decoder> final_decoder_;
  VideoFrameMemo final_memo_;
  std::mutex cadence_mutex_;
  std::condition_variable_any cadence_ready_;  // a cancelled waiter (stop token) stops waiting
  std::shared_ptr<const core::VideoCadence> cadence_;
  std::jthread cadence_worker_;
  std::jthread worker_;
  // Last: stops and joins before the decoder and state it reads are destroyed.
  std::jthread exact_worker_;
  // Per-frame luma changes of one time segment of a tiny CPU decode. change < 0
  // marks a first sample whose predecessor lies in the previous segment.
  struct CadenceScan final {
    std::vector<double> begins;
    std::vector<float> change, first_luma, last_luma;
    bool complete{};
  };
  static float luma_difference(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.empty() || a.size() != b.size()) return 1;
    double sum{};
    for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i] - b[i]);
    return float(sum / double(a.size()));
  }
  CadenceScan scan_cadence(double from, double to, std::stop_token stop) const {
    CadenceScan scan;
    const auto open = [&] { return std::make_unique<CacheReader>(path_, executable_, false, std::shared_ptr<void>{}, std::shared_ptr<void>{}, stop, 96u); };
    auto reader = open();
    int failures{};
    std::vector<float> previous;
    auto& begins = scan.begins;
    double time = from;
    for (; !stop.stop_requested() && time < to;) {
      std::shared_ptr<const core::ImagePixels> pixels;
      try { pixels = reader->frame(time); } catch (const std::exception&) {
        // Skip an undecodable sample with a fresh decoder; its successor counts
        // as unique (no trusted predecessor). Persistent failure ends the scan.
        if (++failures > 8 || begins.size() < 2) { scan.last_luma = std::move(previous); return scan; }
        time += begins.back() - begins[begins.size() - 2];
        reader = open();
        previous.clear();
        continue;
      }
      if (!pixels || pixels->half_rgba.empty() || !(pixels->frame_end > pixels->frame_begin)) {
        if (pixels && !pixels->half_rgba.empty() && (begins.empty() || pixels->frame_begin > begins.back())) {
          begins.push_back(pixels->frame_begin); scan.change.push_back(1); previous.clear();
        }
        break;
      }
      std::vector<float> luma(pixels->half_rgba.size());
      for (std::size_t i = 0; i < luma.size(); ++i) {
        const auto pixel = core::image_pixel(*pixels, i);
        luma[i] = .2126F * pixel[0] + .7152F * pixel[1] + .0722F * pixel[2];
      }
      if (begins.empty()) scan.first_luma = luma;
      begins.push_back(pixels->frame_begin);
      scan.change.push_back(begins.size() == 1 && from > 0 ? -1.F : luma_difference(luma, previous));
      previous = std::move(luma);
      time = pixels->frame_end;
    }
    scan.last_luma = std::move(previous);
    scan.complete = !stop.stop_requested();
    return scan;
  }
  // One pass over a tiny CPU decode: a sample whose luma barely differs from its
  // predecessor, both absolutely and relative to nearby motion, repeats it.
  // Independent time segments decode in parallel (each seeks to its preceding
  // keyframe) so cached playback is not held back by one long sequential decode.
  std::shared_ptr<const core::VideoCadence> analyze_cadence(std::stop_token stop) const {
    auto cadence = std::make_shared<core::VideoCadence>();
    cadence->ready = true;
    try {
      // Tiny decodes use four codec threads each; at least a second per segment.
      const auto cores = std::max(1u, std::thread::hardware_concurrency());
      const auto segments = std::size_t(std::clamp(std::min<double>(cores / 4, std::floor(duration_)), 1., 16.));
      std::vector<CadenceScan> parts(segments);
      {
        std::vector<std::jthread> workers;
        for (std::size_t k = 0; k < segments; ++k)
          workers.emplace_back([&, k] {
            try {
              parts[k] = scan_cadence(duration_ * double(k) / double(segments),
                  k + 1 == segments ? duration_ : duration_ * double(k + 1) / double(segments), stop);
            } catch (const std::exception&) { parts[k] = {}; }
          });
      }
      std::vector<double> begins; std::vector<float> change, last;
      for (auto& part : parts) {
        for (std::size_t i = 0; i < part.begins.size(); ++i) {
          // A segment starts inside the frame its predecessor ended on.
          if (!begins.empty() && part.begins[i] <= begins.back()) continue;
          begins.push_back(part.begins[i]);
          change.push_back(part.change[i] < 0 ? luma_difference(part.first_luma, last) : part.change[i]);
        }
        if (!part.begins.empty()) last = std::move(part.last_luma);
        if (!part.complete) break;  // a failed segment ends the scan, as a sequential failure did
      }
      if (stop.stop_requested() || begins.size() < 3) return cadence;
      std::vector<std::size_t> unique;
      for (std::size_t i = 0; i < begins.size(); ++i) {
        std::vector<float> nearby;
        for (std::size_t j = i > 6 ? i - 6 : 1; j < std::min(begins.size(), i + 7); ++j) if (j != i) nearby.push_back(change[j]);
        float median = 1;
        if (!nearby.empty()) {
          std::ranges::nth_element(nearby, nearby.begin() + nearby.size() / 2); median = nearby[nearby.size() / 2];
        }
        if (!(i > 0 && change[i] < .004F && change[i] < .15F * median)) unique.push_back(i);
      }
      if (unique.size() == begins.size() || unique.size() < 2) return cadence;  // no repeats
      // Even re-spacing: each unique interval becomes the mean of 12 neighboring
      // intervals (a whole number of 2:3/3:2 pulldown cycles).
      std::vector<double> spacing(unique.size() - 1);
      for (std::size_t k = 0; k + 1 < unique.size(); ++k) spacing[k] = begins[unique[k + 1]] - begins[unique[k]];
      cadence->begins.reserve(unique.size()); cadence->times.reserve(unique.size());
      double time = begins[unique.front()];
      for (std::size_t k = 0; k < unique.size(); ++k) {
        cadence->begins.push_back(begins[unique[k]]); cadence->times.push_back(time);
        if (k + 1 == unique.size()) break;
        const std::size_t first = k > 6 ? k - 6 : 0, last = std::min(spacing.size(), first + 12);
        double sum{}; for (std::size_t j = first; j < last; ++j) sum += spacing[j];
        time += sum / double(last - first);
      }
    } catch (const std::exception&) {
      cadence->begins.clear(); cadence->times.clear();  // analysis is optional; play the source as is
    }
    return cadence;
  }
};
void reclaim_idle_source_frames() {
  auto& registry = source_registry();
  const std::lock_guard registered(registry.mutex);
  for (auto* source : registry.sources) source->release_idle_frames();
}
} // namespace
core::ImageIntent open_recorded_video(const std::filesystem::path& path, std::stop_token stop) {
  const auto modified = std::filesystem::last_write_time(path);
  // Decided once per source; every lane, preview and reader of it inherits the route.
  const auto external = video_decode_executable(path);
  Decoder decoder(path, external, true, std::max(1u, std::thread::hardware_concurrency()), stop);
  auto first = decoder.at(0, stop);
  core::ImageIntent image;
  image.asset = core::make_uuid_v7(); image.locator = media_path(std::filesystem::absolute(path));
  image.name = media_path(path.filename()); image.digest = recording_digest(path, stop);
  if (std::filesystem::last_write_time(path) != modified) throw std::runtime_error("Video changed while opening");
  image.width = decoder.width; image.height = decoder.height;
  image.interpretation = first.pixels ? first.pixels->interpretation : VideoColor{}.interpretation();
  image.video = core::VideoIntent{decoder.duration, decoder.fps};
  image.video->source_out = decoder.duration;
  image.video_source = std::make_shared<Source>(path, external, decoder.duration, std::move(first));
  load_recording_input(image, path, stop);
  return image;
}
} // namespace vecto::application
