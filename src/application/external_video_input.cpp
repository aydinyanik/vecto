#include "external_video_input.hpp"
#include "output_video_process.hpp"
#include "video_codec.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/cpu_budget.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <thread>
#include <vector>

namespace vecto::application {
namespace {
double number(std::string_view value) {
  double result{};
  const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
  return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && std::isfinite(result) ? result : 0.;
}
// Frame threading gains little beyond 16 threads per process (H.264 1440x2560 to
// RGBA on a loaded 64-thread host: 35/50/77/108/116 frames/s for 1/2/4/8/16).
constexpr unsigned kProcessThreads = 16;
// A restart costs about 0.3 s before its first frame (process start, probe,
// keyframe decode): a lane decodes on about 30 frames in that time.
constexpr double kRestartFrames = 30.;
// Frames sent before a restart's requested time: the displayed frame starts at
// or before it, at most one nominal frame earlier at a constant rate.
constexpr double kTrimFrames = 3.;
// A trimmed (accurate) seek sends nothing until its preroll is decoded, and pipe
// reads give up after 30 idle seconds. Decode alone on one thread (FFmpeg 8.1,
// loaded 64-thread host): H.264 High 1440x2560 51 frames/s (187 Mpx/s), HEVC
// 1440x2560 75 (277 Mpx/s), H.264/HEVC 3840x2160 34/36 (278/300 Mpx/s). Prerolls
// of at most 300 frames and 1000 Mpx (about 5 s at the slowest, a sixth of the
// limit) are trimmed; city_walk's 250-frame GOPs (922 Mpx) stay trimmed. Longer
// ones stream from the keyframe, as before trimming existed.
constexpr double kTrimPrerollFrames = 300., kTrimPrerollPixels = 1e9;
std::atomic<std::uint64_t> processes_started{};
// What one source's probe and container index say; shared by every input of the
// same file (lanes, readers, previews), parsed once while any of them is open.
struct SourceInfo final {
  double width{}, height{}, duration{}, fps{}, tick{.001};
  // Keyframe presentation times on the external stream's timeline, ascending;
  // empty when unknown. The keyframe rule holds up to `indexed_until`.
  std::vector<double> keyframes;
  double indexed_until{};
};
// The container's keyframe index, read by the bundled demuxer (the routing
// decision already opens every source with it). Index timestamps are decode
// times (mov) or presentation times (Matroska cues) on the container timeline.
// The first entry is the first frame in decode order, the clip's first frame
// presented: its offset carries every entry onto presentation times, exactly
// for a constant reorder delay (the encoders' norm). `first_frame` is where the
// external -copyts -start_at_zero stream shows that frame (the video's start
// less the earliest start of any stream). An index that ends more than a second
// before the clip's end is partial (a fragmented MP4 lists the fragments parsed
// so far): its keyframes count only up to its last one.
void read_keyframes(SourceInfo& info, const std::filesystem::path& source, double first_frame) {
  AVFormatContext* format{};
  if (avformat_open_input(&format, media_path(source).c_str(), nullptr, nullptr) < 0) return;
  const int index = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (index >= 0) {
    auto* stream = format->streams[index];
    const double base = av_q2d(stream->time_base);
    if (base > 0. && base < .1) info.tick = base;
    const int count = avformat_index_get_entries_count(stream);
    const auto* first = count > 0 ? avformat_index_get_entry(stream, 0) : nullptr;
    const auto origin = first ? first->timestamp : 0;
    double last = -std::numeric_limits<double>::infinity();
    for (int i = 0; first && i < count; ++i)
      if (const auto* entry = avformat_index_get_entry(stream, i)) {
        const double time = double(entry->timestamp - origin) * base + first_frame;
        last = std::max(last, time);
        if (entry->flags & AVINDEX_KEYFRAME) info.keyframes.push_back(time);
      }
    std::ranges::sort(info.keyframes);
    if (!info.keyframes.empty())
      info.indexed_until = last >= info.duration - 1. ? std::numeric_limits<double>::infinity() : info.keyframes.back();
  }
  avformat_close_input(&format);
}
SourceInfo probe_source(const std::filesystem::path& source, const std::filesystem::path& executable,
                        const std::filesystem::path& log, std::stop_token stop) {
  auto probe = executable.parent_path() / executable.filename().string().replace(0, 6, "ffprobe");
  OutputVideoProcess metadata(video_path(probe), {"-v", "error", "-protocol_whitelist", "file,pipe",
      "-select_streams", "v:0", "-show_entries", "stream=width,height,avg_frame_rate,duration,start_time:format=duration,start_time",
      "-of", "default", video_path(source)}, log, stop, true);
  std::string text; std::array<std::uint8_t, 4096> buffer{};
  while (const auto count = metadata.read(buffer)) {
    if (text.size() + count > 65536) throw std::runtime_error("External video metadata exceeds its limit");
    text.append(reinterpret_cast<const char*>(buffer.data()), count);
  }
  metadata.finish();
  SourceInfo info;
  double video_start{}, format_start{};
  bool in_format{};
  std::istringstream lines(text); std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line == "[FORMAT]") in_format = true;
    const auto equals = line.find('=');
    if (equals == std::string::npos) continue;
    const auto key = line.substr(0, equals), value = line.substr(equals + 1);
    if (key == "width") info.width = number(value);
    if (key == "height") info.height = number(value);
    if (key == "duration" && info.duration <= 0) info.duration = number(value);
    if (key == "start_time") (in_format ? format_start : video_start) = number(value);
    if (key == "avg_frame_rate") {
      const auto slash = value.find('/');
      info.fps = slash == std::string::npos ? number(value) : number(value.substr(0, slash)) / number(value.substr(slash + 1));
    }
  }
  if (info.width <= 0 || info.height <= 0 || info.width > 4096 || info.height > 4096 || info.duration <= 0 ||
      !std::isfinite(info.fps) || info.fps <= 0 || info.fps > 240)
    throw std::runtime_error("Unsupported external video dimensions, duration or frame rate");
  read_keyframes(info, source, video_start - format_start);
  return info;
}
std::shared_ptr<const SourceInfo> source_info(const std::filesystem::path& source, const std::filesystem::path& executable,
                                              const std::filesystem::path& log, std::stop_token stop) {
  static std::mutex mutex;
  static std::map<std::string, std::weak_ptr<const SourceInfo>> known;
  std::error_code error;
  const auto size = std::filesystem::file_size(source, error);
  const auto modified = std::filesystem::last_write_time(source, error).time_since_epoch().count();
  const auto key = video_path(source) + '\n' + video_path(executable) + '\n' + std::to_string(size) + '\n' + std::to_string(modified);
  {
    std::lock_guard lock(mutex);
    if (const auto found = known.find(key); found != known.end())
      if (auto info = found->second.lock()) return info;
  }
  auto info = std::make_shared<const SourceInfo>(probe_source(source, executable, log, stop));
  std::lock_guard lock(mutex);
  std::erase_if(known, [](const auto& entry) { return entry.second.expired(); });
  known[key] = info;
  return info;
}
#if defined(__GLIBC__)
// Runs one input's av_read_frame calls on its own thread; the caller waits for each.
class PacketReader final {
 public:
  PacketReader() : thread_([this] { run(); }) {}
  PacketReader(const PacketReader&) = delete;
  PacketReader& operator=(const PacketReader&) = delete;
  ~PacketReader() {
    { std::lock_guard lock(mutex_); quit_ = true; }
    wake_.notify_one(); thread_.join();
  }
  int read(AVFormatContext* format, AVPacket* packet) {
    std::unique_lock lock(mutex_);
    format_ = format; packet_ = packet; pending_ = true; wake_.notify_one();
    done_.wait(lock, [this] { return !pending_; });
    return result_;
  }
 private:
  void run() {
    std::unique_lock lock(mutex_);
    for (;;) {
      wake_.wait(lock, [this] { return pending_ || quit_; });
      if (quit_) return;
      lock.unlock(); const int result = av_read_frame(format_, packet_); lock.lock();
      result_ = result; pending_ = false; done_.notify_one();
    }
  }
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  AVFormatContext* format_{};
  AVPacket* packet_{};
  int result_{};
  bool pending_{}, quit_{};
  std::thread thread_; // last: starts once the members above exist
};
#endif
}
ExternalThreadLeases external_video_thread_leases() {
  const auto usage = core::CpuBudget::shared().processes();
  return {usage.processes, usage.threads, usage.charged, usage.deficit};
}
struct ExternalVideoInput::State final {
  std::filesystem::path source, executable, temporary;
  std::shared_ptr<const SourceInfo> info;
  std::unique_ptr<OutputVideoProcess> process;
  AVIOContext* io{};
  std::stop_token stop;
  std::string failure;
  bool eof{}, from_start{}, unread{};
  unsigned output_width{}, output_height{};
  // The process's decode threads from the process CPU budget (one lease per input, reused by every start).
  std::unique_ptr<core::ProcessThreads> lease;
#if defined(__GLIBC__)
  std::unique_ptr<PacketReader> reader; // idle between reads; joined before the stream closes
#endif
  void clear_io() {
    if (io) av_freep(&io->buffer);
    avio_context_free(&io);
  }
  void stop_process() { process.reset(); if (lease) lease->stop(); }
  ~State() {
    stop_process(); clear_io();
    std::error_code error;
    if (!temporary.empty()) std::filesystem::remove_all(temporary, error);
  }
  // Whether the index shows the keyframe before `seconds` within a preroll a
  // trimmed restart decodes well inside the pipe's idle limit.
  [[nodiscard]] bool short_preroll(double seconds) const {
    const auto& keys = info->keyframes;
    if (keys.empty() || seconds > info->indexed_until) return false;
    const auto after = std::ranges::upper_bound(keys, seconds + 0.000001);
    if (after == keys.begin()) return false;
    const double frames = (seconds - *std::prev(after)) * info->fps;
    return frames <= std::min(kTrimPrerollFrames, kTrimPrerollPixels / (info->width * info->height));
  }
};
std::uint64_t external_video_processes_started() noexcept { return processes_started.load(); }
ExternalVideoInput::ExternalVideoInput(const std::filesystem::path& source,
    const std::filesystem::path& executable, unsigned threads, std::stop_token stop, unsigned max_side) : state_(std::make_unique<State>()) {
  auto& s = *state_; s.source = std::filesystem::absolute(source); s.executable = executable;
  s.lease = std::make_unique<core::ProcessThreads>(core::CpuBudget::shared(),
      std::clamp(threads == kExternalAllCores ? core::CpuBudget::shared().cores() : threads, 1u, kProcessThreads));
  std::random_device random;
  for (int i = 0; i < 20 && s.temporary.empty(); ++i) {
    auto path = std::filesystem::temp_directory_path() / ("vecto-video-" + std::to_string(random()) + std::to_string(random()));
    if (std::filesystem::create_directory(path)) s.temporary = std::move(path);
  }
  if (s.temporary.empty()) throw std::runtime_error("Could not create external video scratch directory");
  s.info = source_info(s.source, executable, s.temporary / "probe.log", stop);
  const auto width = s.info->width, height = s.info->height;
  if (max_side && std::max(width, height) > max_side) {
    const auto scale = max_side / std::max(width, height);
    s.output_width = std::max(1u, static_cast<unsigned>(std::lround(width * scale)));
    s.output_height = std::max(1u, static_cast<unsigned>(std::lround(height * scale)));
  }
}
ExternalVideoInput::~ExternalVideoInput() = default;
double ExternalVideoInput::duration() const { return state_->info->duration; }
double ExternalVideoInput::fps() const { return state_->info->fps; }
void ExternalVideoInput::set_stop(std::stop_token stop) { state_->stop = stop; }
void ExternalVideoInput::set_active(bool active) { state_->lease->set_active(active); }
bool ExternalVideoInput::from_start() const noexcept { return state_->from_start; }
bool ExternalVideoInput::fresh() const noexcept { return state_->from_start && state_->unread; }
int ExternalVideoInput::read(AVFormatContext* format, AVPacket* packet) {
  auto& s = *state_;
  s.unread = false;
#if defined(__GLIBC__)
  if (!s.reader) s.reader = std::make_unique<PacketReader>();
  const int result = s.reader->read(format, packet);
#else
  const int result = av_read_frame(format, packet);
#endif
  // The pipe's own failure (a timeout, a cancelled read) says more than the demuxer's.
  if (!s.failure.empty()) { av_packet_unref(packet); throw std::runtime_error(s.failure); }
  return result;
}
std::optional<double> ExternalVideoInput::rebalance_keyframe(double from, double to) const {
  const auto& keys = state_->info->keyframes;
  const auto key = std::ranges::upper_bound(keys, from + 0.000001);
  if (key == keys.end() || *key > to + 0.000001 || *key > state_->info->indexed_until || !state_->lease->rebalance_wanted()) return {};
  return *key;
}
bool ExternalVideoInput::restart_faster(double from, double to) const {
  const auto& info = *state_->info;
  const auto& keys = info.keyframes;
  const double reach = kRestartFrames / info.fps;
  // Where the index does not reach, the preroll is unknown: restart beyond a second, as before.
  if (keys.empty() || to > info.indexed_until) return to > from + std::max(1., reach);
  const auto after = std::ranges::upper_bound(keys, to + 0.000001);
  return after != keys.begin() && *std::prev(after) > from + reach;
}
void ExternalVideoInput::open(AVFormatContext*& format, double seconds, std::stop_token stop, bool from_keyframe, bool at_keyframe) {
  auto& s = *state_; const auto& info = *s.info;
  avformat_close_input(&format); s.stop_process(); s.clear_io(); s.stop = stop; s.failure.clear(); s.eof = false;
  // Accurate input seeking decodes from the preceding keyframe and drops frames
  // before the start inside the process, so the preroll is neither converted nor sent.
  // FFmpeg rounds the seek time to the source's ticks: a keyframe start begins a tick early.
  const bool trimmed = !from_keyframe && seconds - kTrimFrames / info.fps > 0. && s.short_preroll(seconds);
  // A start exactly at a keyframe seeks half a tick after it: a tick early would decode from the previous one.
  const double start = std::max(0., trimmed ? seconds - kTrimFrames / info.fps : at_keyframe ? seconds + info.tick / 2 : seconds - info.tick - .000002);
  s.from_start = s.unread = start <= 0.;
  std::ostringstream time; time.imbue(std::locale::classic()); time.precision(17); time << start;
  try {
    // A playback cache job holds a core and waits on this process: its first thread runs on that core.
    const auto threads = s.lease->start();
    std::vector<std::string> arguments{
        "-v", "error", "-nostdin", "-threads", std::to_string(threads), "-filter_threads", "1",
        "-protocol_whitelist", "file,pipe", "-ss", time.str()};
    if (!trimmed) arguments.push_back("-noaccurate_seek");
    arguments.insert(arguments.end(), {"-copyts", "-start_at_zero", "-i", video_path(s.source), "-map", "0:v:0", "-an", "-sn", "-dn"});
    if (s.output_width) {
      arguments.push_back("-vf");
      arguments.push_back("scale=" + std::to_string(s.output_width) + ':' + std::to_string(s.output_height) + ":flags=bilinear");
    }
    arguments.insert(arguments.end(), {"-c:v", "rawvideo", "-threads", "1", "-pix_fmt", "rgba",
        "-fps_mode", "passthrough", "-f", "nut", "pipe:1"});
    s.process = std::make_unique<OutputVideoProcess>(video_path(s.executable), arguments, s.temporary / "decode.log", stop, true);
    ++processes_started;
    auto* buffer = static_cast<unsigned char*>(av_malloc(32768));
    if (!buffer) throw std::bad_alloc();
    s.io = avio_alloc_context(buffer, 32768, 0, &s, [](void* opaque, std::uint8_t* data, int size) -> int {
      auto& state = *static_cast<State*>(opaque);
      if (state.eof || !state.process) return AVERROR_EOF;
      try {
        const auto count = state.process->read({data, static_cast<std::size_t>(size)}, state.stop);
        if (!count) { state.process->finish(); state.eof = true; return AVERROR_EOF; }
        return static_cast<int>(count);
      } catch (const std::exception& error) { state.failure = error.what(); return AVERROR_EXTERNAL; }
    }, nullptr, nullptr);
    if (!s.io) { av_free(buffer); throw std::bad_alloc(); }
    format = avformat_alloc_context();
    if (!format) throw std::bad_alloc();
    format->pb = s.io; format->flags |= AVFMT_FLAG_CUSTOM_IO;
    const auto result = avformat_open_input(&format, nullptr, av_find_input_format("nut"), nullptr);
    if (!s.failure.empty()) throw std::runtime_error(s.failure);
    video_check(result, "Read external FFmpeg frame stream");
  } catch (...) {
    // A failed start keeps no process or threads; the stream reads as ended.
    s.stop_process(); s.eof = true; s.from_start = s.unread = false;
    throw;
  }
}
namespace {
struct RgbaTables final {
  std::array<std::array<std::uint16_t, 256>, 3> color{};
  std::array<std::array<float, 256>, 3> linear{};
  [[nodiscard]] core::HalfPixel at(const std::uint8_t* p) const noexcept {
    if (p[3] == 255) {
      return {color[0][p[0]], color[1][p[1]], color[2][p[2]], 0x3C00};
    }
    if (p[3] == 0) return {};
    const float alpha = p[3] / 255.F;
    return core::float_to_half_pixel({
        linear[0][p[0]] * alpha,
        linear[1][p[1]] * alpha,
        linear[2][p[2]] * alpha,
        alpha});
  }
};
// Convert code / 255 through the per-channel sRGB-to-working processor, then
// premultiply before half-float quantization. Float tables retain the processor
// output until coverage is applied. Mixed pixels must match that full conversion
// exactly before the tables are used.
std::optional<RgbaTables> build_tables() {
  const color::Processor processor{color::Direction::srgb_to_working};
  RgbaTables tables;
  std::vector<color::Pixel> levels(256);
  for (unsigned k = 0; k < 256; ++k) levels[k] = {k / 255.f, k / 255.f, k / 255.f, 1.f};
  processor.apply(levels);
  for (unsigned k = 0; k < 256; ++k) {
    for (unsigned c = 0; c < 3; ++c) {
      tables.color[c][k] = core::float_to_half(levels[k][c]);
      tables.linear[c][k] = levels[k][c];
    }
  }
  std::vector<std::array<std::uint8_t, 4>> codes(65536);
  std::vector<color::Pixel> probe(codes.size());
  for (std::size_t i = 0; i < codes.size(); ++i) {
    codes[i] = {std::uint8_t(i), std::uint8_t(i >> 8), std::uint8_t(i * 151 + 7), std::uint8_t(i % 5 ? 255 : i * 97)};
    for (unsigned c = 0; c < 4; ++c) probe[i][c] = codes[i][c] / 255.f;
  }
  processor.apply(probe);
  for (std::size_t i = 0; i < codes.size(); ++i) {
    const float alpha = probe[i][3];
    for (unsigned c = 0; c < 3; ++c) {
      probe[i][c] *= alpha;
    }
    if (tables.at(codes[i].data()) != core::float_to_half_pixel(probe[i])) {
      return std::nullopt;
    }
  }
  return tables;
}
}
bool external_rgba_to_working(const std::uint8_t* rgba, int stride, unsigned width, unsigned height, core::HalfPixel* out) {
  static const auto tables = [] { try { return build_tables(); } catch (const std::exception&) { return std::optional<RgbaTables>{}; } }();
  if (!tables) return false;
  // Memory bound: a 1440x2560 frame takes about 9 ms on one thread; up to four bands of at least 64 rows.
  const auto bands = std::clamp(height / 64, 1u, 4u);
  core::parallel_work(bands, std::size_t(width) * height, [&](std::size_t band) {
    for (auto y = unsigned(height * band / bands); y < unsigned(height * (band + 1) / bands); ++y) {
      const auto* row = rgba + std::ptrdiff_t(y) * stride;
      auto* target = out + std::size_t(y) * width;
      for (unsigned x = 0; x < width; ++x) target[x] = tables->at(row + std::size_t(x) * 4);
    }
  }, core::WorkOrder::stable);
  return true;
}
} // namespace vecto::application
