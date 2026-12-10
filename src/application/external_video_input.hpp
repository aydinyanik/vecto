#pragma once
#include "vecto/core/image_intent.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>

struct AVFormatContext;
struct AVPacket;
namespace vecto::application {
// A request for every logical core, within the per-process cap of 16 like every
// request (the final-render decoder; 16 threads decode as fast as 64 here, and
// more would take the cores its own frame conversion needs).
inline constexpr unsigned kExternalAllCores = 0;
// External codecs execute out of process; the bundled library sees only raw
// frames in a timestamped NUT stream. A decoder lane owns one streaming process.
// Every process takes its decode threads from the process CPU budget when it
// starts (core::ProcessThreads): a foreground process its fair share among the
// foreground processes, a playback cache lane's its share of the cores free then
// (at least one thread).
class ExternalVideoInput final {
 public:
  // `threads`: the request, capped at 16 per process.
  ExternalVideoInput(const std::filesystem::path& source, const std::filesystem::path& executable,
                     unsigned threads, std::stop_token, unsigned max_side = 0);
  ~ExternalVideoInput();
  // Starts a process at the keyframe before `seconds`. Where the keyframe index
  // shows a short preroll it sends only the frames from three nominal frames
  // before `seconds` on (the preroll is decoded and dropped in the process);
  // otherwise, and with `from_keyframe` (a backward span), it sends every frame
  // from that keyframe on. A first frame after `seconds` (a longer held frame) is
  // the caller's to detect: it restarts from an earlier time. `at_keyframe`:
  // `seconds` is a keyframe of the index and the process starts exactly there.
  void open(AVFormatContext*&, double seconds, std::stop_token, bool from_keyframe = false, bool at_keyframe = false);
  void set_stop(std::stop_token);
  // An idle process (its decoder waits for requests between them, its pipe full)
  // returns its cores and does not count towards the share of processes that
  // start meanwhile. Waking, it keeps its threads and is charged again (a cache
  // lane's process only the cores free then); its share is recomputed when it
  // starts again.
  void set_active(bool);
  // A keyframe in (from, to] at which a sequential reader should restart the
  // process because its share of the CPU budget changed at least twofold
  // (core::ProcessThreads::rebalance_wanted); empty otherwise.
  [[nodiscard]] std::optional<double> rebalance_keyframe(double from, double to) const;
  // av_read_frame of the stream `open` started. FFmpeg allocates every raw frame
  // packet (14.7 MB at 1440x2560) in the reading thread's malloc arena, and glibc
  // keeps up to twice the largest freed mapped block resident at the top of each
  // arena that churned one. On glibc the packets are therefore read on this
  // input's own thread: the arenas holding them are bounded by the inputs open at
  // a time, not by every worker thread that ever decoded a frame.
  [[nodiscard]] int read(AVFormatContext*, AVPacket*);
  // Whether restarting reaches `to` sooner than decoding on from the frame at
  // `from`: only when the keyframe before `to` lies beyond `from` by more than a
  // restart costs. Where the keyframe index does not reach `to` (no index, or a
  // partial one such as a fragmented MP4's), by distance alone.
  [[nodiscard]] bool restart_faster(double from, double to) const;
  // The running process began at the clip's first frame.
  [[nodiscard]] bool from_start() const noexcept;
  // ... and nothing has been read from it yet: its next frame is the clip's first.
  [[nodiscard]] bool fresh() const noexcept;
  double duration() const;
  double fps() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
// External decode processes started in this process (diagnostic for tests and benches).
[[nodiscard]] std::uint64_t external_video_processes_started() noexcept;
// Running external processes, the decode threads they run and the cores of the
// process CPU budget they are charged for (diagnostic).
struct ExternalThreadLeases final { std::size_t processes{}; unsigned threads{}, charged{}, deficit{}; };
[[nodiscard]] ExternalThreadLeases external_video_thread_leases();
// Working-space half pixels of a straight 8-bit RGBA frame: per-channel tables
// built from the colour processor reproduce its result bit for bit, which is
// verified once against the processor. False when they do not (the caller then
// converts through the processor). Bands of rows convert on the shared work pool
// (serially on a playback cache worker, which already holds its CPU slot).
bool external_rgba_to_working(const std::uint8_t* rgba, int stride, unsigned width, unsigned height, core::HalfPixel* out);
} // namespace vecto::application
