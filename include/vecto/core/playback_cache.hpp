#pragma once

#include "vecto/core/playback_cache_timing.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vecto::core {
enum class PlaybackCacheMode : std::uint8_t { off, vectors_effects, full_frames };
enum class PlaybackCacheKind : std::uint8_t { scene, effect, frame, pixels, scratch };
// simulation: only kept 3D particle images (PlaybackCache::invalidate_except_checked); the
// frame renders again without replaying its simulation.
enum class PlaybackCoverage : std::uint8_t { missing, vectors, resident, disk, previous_view, simulation };
// Full Frames image resolution. Canvas Zoom caches the viewport at its zoom; Output
// caches the active artboard at its active render setting's output resolution with
// the export pipeline, so Output can reuse Final frames (docs/features/render-export.md).
enum class PlaybackCacheResolution : std::uint8_t { canvas_zoom, output };
// Output-resolution views ("output:...") are independent of canvas zoom: their keys
// ignore the evaluation view scale, so zoom and pan keep their frames.
[[nodiscard]] inline bool playback_output_view(std::string_view view) noexcept { return view.starts_with("output:"); }
struct PlaybackDiskLocation final {
  std::string path;
  std::uint64_t quota{16ULL << 30};
  friend bool operator==(const PlaybackDiskLocation&, const PlaybackDiskLocation&) = default;
};
struct PlaybackCachePreferences final {
  PlaybackCacheMode mode{PlaybackCacheMode::vectors_effects};
  std::uint64_t ram_limit{}, gpu_limit{}; // Zero means finite, conservative Auto.
  bool disk_enabled{true};
  // High quality caches at EvaluationQuality::final (matching export); off keeps
  // the Interactive playback quality. Lower-quality live frames are only drafts.
  bool high_quality{true};
  PlaybackCacheResolution resolution{PlaybackCacheResolution::canvas_zoom};
  // Keep automatic filling running while the timeline plays, not only while paused.
  bool fill_during_playback{true};
  std::vector<PlaybackDiskLocation> locations;
  friend bool operator==(const PlaybackCachePreferences&, const PlaybackCachePreferences&) = default;
};
// Where a fill was refused or waited (diagnostic counters, PlaybackCacheMetrics::fill).
enum class PlaybackFillEvent : std::uint8_t {
  scene_refused,      // an evaluated frame's scene or lane scratch did not fit: the pass stops
  render_retry,       // a rendered frame did not fit while RAM copies pending can free room: render it again
  render_incomplete,  // a rendered frame did not fit with nothing to free: marked as a gap
  render_gpu_wait,    // no GPU room to render into yet: waits for RAM copies
  render_throttle,    // rendering waits for RAM copies of the frames already rendered
  readback_wait,      // a RAM copy's staging did not fit: retried on a later idle tick
  ram_copy_refused,   // a finished RAM copy did not fit the ledger
  resume,             // a budget-limited pass resumed
  count
};
struct PlaybackCacheMetrics final {
  std::uint64_t ram{}, gpu{}, peak_ram{}, peak_gpu{}, ram_limit{}, gpu_limit{};
  std::uint64_t gpu_memory_budget{}; // Driver budget; zero means conservative fallback.
  std::uint64_t hits{}, misses{}, evictions{}, rejected{}, scene_hits{}, frame_hits{};
  std::uint64_t disk_hits{}, disk_writes{}, disk_bytes{}, readbacks{}, readback_bytes{};
  std::uint64_t backing_revision{}; // New usable backing, not submissions or rereads of disk-backed pixels.
  std::uint64_t scratch{}, peak_scratch{}, revision{};
  unsigned workers{}, peak_workers{}, worker_limit{};
  std::array<std::uint64_t, std::size_t(PlaybackFillEvent::count)> fill{};
};
struct PlaybackLocationUsage final {
  std::string path, error{};
  std::uint64_t used{}, free{};
};
struct PlaybackSession;
struct PlaybackCoverageRun final { std::int32_t first{}, last{}; PlaybackCoverage state{}; };
struct PlaybackCpuLease final { unsigned count{}; std::shared_ptr<void> lifetime; };
struct PlaybackFrameSpan final {
  double first{}, last{};
  friend bool operator==(const PlaybackFrameSpan&, const PlaybackFrameSpan&) = default;
};
// Effect address prefix of images their drawer validates against its current input before use
// (3D particle images); rendered edits keep them (PlaybackCache::invalidate_except_checked).
inline constexpr std::string_view kPlaybackCheckedAddress = "checked:";
struct PlaybackTimeMap final {
  std::vector<PlaybackFrameSpan> holds;
  std::shared_ptr<void> accounting;
};
// Content identity is separate from the cancellation/publication ticket. The
// session namespace intentionally prevents unvalidated cross-process reuse.
struct PlaybackFrameKey final {
  std::weak_ptr<PlaybackSession> session;
  std::uint64_t session_id{}, source{}, publication{};
  std::string evaluation;
  double frame{};
  std::uint8_t quality{};
  std::uint64_t storage{}; // Explicit clears/configuration changes start a new retention epoch.
  std::uint64_t range_ticket{}; // Admission only; published frames outlive a range cancellation.
  std::shared_ptr<const PlaybackTimeMap> time_map{};
  double view_scale{1.0}; // Exact evaluation identity; other scales are coverage-only hints.
  [[nodiscard]] PlaybackFrameSpan span() const;
  [[nodiscard]] std::string key(PlaybackCacheKind, std::string_view suffix = {}) const;
};
struct PlaybackSession final {
  PlaybackSession();
  ~PlaybackSession();
  std::uint64_t id{};
  std::atomic<std::uint64_t> source{1}, publication{1}, range_generation{1};
  std::atomic<std::uint64_t> storage{1};
  std::atomic<bool> building{}, rendering{}, idle_suspended{}, budget_limited{};
  std::atomic<std::uint64_t> completed{}, requested{}, rendered{};
  std::atomic<std::uint64_t> retry_ram{}, retry_gpu{}; // Refused working-set charges for the current range.
  PlaybackCacheTiming timing;
  // Accessed through PlaybackCache, never concurrently without its lock.
  std::stop_source range_stop;
  std::string view;
  PlaybackFrameKey current;
  PlaybackFrameKey range;
  std::int32_t range_first{}, range_last{};
  // Held frames (span starts, as bits) a track edit left unchanged, each with the oldest
  // publication whose entries for it are still current (retain_frames; invalidate() clears them).
  std::unordered_map<std::uint64_t, std::uint64_t> carried;
  // Timeline playback (loop) range; retention prefers frames needed soonest.
  std::int32_t playback_first{0}, playback_last{-1};
};
struct PlaybackAllocation final {
  const void* identity{}; // Shared geometry/images/programs are charged once.
  std::uint64_t bytes{};
  bool gpu{};
};
struct PlaybackCacheValue final {
  std::shared_ptr<const void> payload;
  std::shared_ptr<void> accounting;
  PlaybackFrameKey frame;
  PlaybackCacheKind kind{};
};
using PlaybackValue = std::shared_ptr<const PlaybackCacheValue>;
struct PlaybackPixels final {
  std::uint32_t width{}, height{}, row_bytes{};
  // Version 1: lossless, premultiplied RGBA F16 in the renderer's linear working space.
  std::vector<std::byte> bytes;
  // Sizes `bytes` to `size` in page-backed storage (vecto/core/page_backed_memory.hpp): a RAM-tier
  // frame is mapped on its own and returns to the system when the cache releases it.
  void allocate(std::size_t size);
  // The cache ledger charge: the bytes in use, not reserved padding.
  [[nodiscard]] PlaybackAllocation allocation() const noexcept { return {bytes.data(), bytes.size(), false}; }
};

class PlaybackCache final {
 public:
  static PlaybackCache& instance();
  ~PlaybackCache();
  PlaybackCache(const PlaybackCache&) = delete;
  PlaybackCache& operator=(const PlaybackCache&) = delete;
  [[nodiscard]] PlaybackCachePreferences preferences() const;
  // Filesystem validation is blocking: call on the shared worker queue. All
  // locations validate before the previous configuration is replaced.
  [[nodiscard]] std::string configure(const PlaybackCachePreferences&, bool validate_locations = true);
  void set_mode(PlaybackCacheMode);
  void set_high_quality(bool);
  void set_resolution(PlaybackCacheResolution);
  void set_fill_during_playback(bool);
  // GPU bytes of rendered images that no RAM or disk copy backs yet.
  [[nodiscard]] std::uint64_t unbacked_gpu() const;
  // EvaluationQuality (as stored in PlaybackFrameKey::quality) of cached frames.
  [[nodiscard]] std::uint8_t quality() const;
  // Called once a second with the driver budget and this process's usage.
  // `peak_usage` is the highest usage since the previous reading (0: `usage`):
  // effect passes allocate and free gigabytes in bursts between readings. The
  // cache leaves room for other usage now plus the highest burst of the last
  // 30 readings, which then decays, so it never fills into memory bursts need.
  void set_gpu_memory_budget(std::uint64_t budget, std::uint64_t usage, bool shared_memory,
                             std::uint64_t peak_usage = 0);
  // GPU memory pressure: evicts at least `bytes` of GPU images, frames farthest
  // from the playhead first, until the next budget reading.
  void relieve_gpu(std::uint64_t bytes);
  [[nodiscard]] PlaybackCacheMetrics metrics() const;
  [[nodiscard]] std::vector<PlaybackLocationUsage> locations() const;
  [[nodiscard]] bool valid(const PlaybackFrameKey&) const;
  [[nodiscard]] PlaybackValue find(const std::string& key, const PlaybackFrameKey&, bool count = true);
  [[nodiscard]] PlaybackValue retain(std::string key, const PlaybackFrameKey&,
      PlaybackCacheKind, std::shared_ptr<const void>, std::vector<PlaybackAllocation>, bool replace = false);
  // Check publication/range validity under the same lock as removal.
  void discard(const std::string& key, const PlaybackFrameKey&);
  // required_source accounts bounded authored packed data/validation even when the
  // cache soft limit is full; expanded caches must use ordinary admission.
  [[nodiscard]] std::shared_ptr<void> reserve(std::uint64_t bytes, bool scratch = true, bool gpu = false, bool required_source = false);
  // Charges `bytes` only when they fit beside the charges now, evicting only stale entries for them; empty
  // when they do not fit. For work that can wait (RAM-copy staging) or memory held only for speed (kept
  // driver transfer blocks): neither may cost a completed frame. RAM charges count as scratch.
  [[nodiscard]] std::shared_ptr<void> reserve_if_free(std::uint64_t bytes, bool gpu);
  void invalidate(const std::shared_ptr<PlaybackSession>&, bool source_changed = false);
  // The frame spans the session holds for `evaluation` (an edit then checks each with retain_frames).
  [[nodiscard]] std::vector<PlaybackFrameSpan> retained_spans(const std::shared_ptr<PlaybackSession>&,
                                                              std::string_view evaluation) const;
  // invalidate() for an edit that left some frames unchanged: what the session holds for the
  // frames `keep` accepts stays valid under the new publication (PlaybackSession::carried), with
  // its keys; every other frame goes, its disk record too.
  void retain_frames(const std::shared_ptr<PlaybackSession>&, const std::function<bool(const PlaybackFrameKey&)>& keep);
  // invalidate() for a rendered edit: every frame goes, but checked images (effect addresses
  // starting with kPlaybackCheckedAddress, whose drawers compare each with its current input
  // before use) stay under their keys in the new publication, their RAM and disk copies too.
  void invalidate_except_checked(const std::shared_ptr<PlaybackSession>&);
  [[nodiscard]] PlaybackFrameKey begin_range(PlaybackFrameKey, std::int32_t first, std::int32_t last);
  void cancel_range(const std::shared_ptr<PlaybackSession>&);
  // Worker updates validate their admission ticket under the range-state lock.
  void finish_building(const PlaybackFrameKey&, bool empty = false);
  void note_completed(const PlaybackFrameKey&, std::uint64_t frames);
  void note_budget_limited(const PlaybackFrameKey&, std::uint64_t ram = 0, std::uint64_t gpu = 0);
  [[nodiscard]] std::stop_token range_stop_token(const PlaybackFrameKey&) const;
  void clear(std::uint64_t session_id = 0);
  void clear_disk(std::optional<std::string> root = {});
  void register_session(const std::shared_ptr<PlaybackSession>&);
  void close_session(std::uint64_t);
  void set_view(const PlaybackFrameKey&, std::string view);
  // Idle rendering follows the coordinator even when a Final scene bypasses reuse.
  [[nodiscard]] PlaybackFrameKey current_context(const PlaybackFrameKey&) const;
  void set_playback_range(const std::shared_ptr<PlaybackSession>&, std::int32_t first, std::int32_t last);
  void prefetch(const PlaybackFrameKey&, const std::string& view);
  [[nodiscard]] std::string view(const PlaybackFrameKey&) const;
  [[nodiscard]] PlaybackCoverage coverage(const PlaybackFrameKey&, double frame) const;
  [[nodiscard]] std::vector<PlaybackCoverageRun> coverage_runs(const PlaybackFrameKey&, std::int32_t first, std::int32_t last) const;
  void mark_rendered(const PlaybackFrameKey&, std::string view,
                     std::vector<std::string> required, bool full_frame, bool complete = true);
  [[nodiscard]] PlaybackValue next_unrendered(const PlaybackFrameKey&, const std::string& view, bool renders_in_flight = false);
  void enqueue(std::function<void()> work, bool foreground = false);
  [[nodiscard]] unsigned worker_limit() const;
  [[nodiscard]] static bool on_worker();
  [[nodiscard]] PlaybackCpuLease reserve_cpus(unsigned requested);
  void set_foreground_busy(bool);
  // An interactive frame was submitted: background jobs start again only after a short settle,
  // so the next frame of the interaction finds the cores free. A completed stroke uses zero.
  void note_interaction(std::chrono::milliseconds settle = std::chrono::milliseconds{100});
  [[nodiscard]] bool foreground_busy() const;
  [[nodiscard]] std::uint64_t disk_ticket() const;
  [[nodiscard]] bool has_backing(const std::string& key, const PlaybackFrameKey&) const;
  void write_pixels(std::string key, PlaybackFrameKey, std::shared_ptr<const PlaybackPixels>, std::shared_ptr<void> staging,
                    std::uint64_t disk_ticket, std::function<void(bool)> finished = {});
  void request_pixels(const std::string& key, const PlaybackFrameKey&);
  void note_readback(std::uint64_t bytes);
  void note_fill(PlaybackFillEvent);
 private:
  PlaybackCache();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
class PlaybackForeground final {
 public:
  PlaybackForeground() { PlaybackCache::instance().set_foreground_busy(true); }
  ~PlaybackForeground() { PlaybackCache::instance().set_foreground_busy(false); }
  PlaybackForeground(const PlaybackForeground&) = delete;
  PlaybackForeground& operator=(const PlaybackForeground&) = delete;
};
} // namespace vecto::core
