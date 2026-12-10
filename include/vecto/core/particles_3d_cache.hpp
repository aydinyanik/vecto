#pragma once
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/spatial.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// 3D particle disk cache (particles-3d.md 7.7, P3D-005): a baked sequence of one System's GPU
// particle state, one record per document frame, that playback, output and vecto-cli read
// instead of simulating. Records hold the state rows the renderer reads, losslessly: the
// state channels (particles_3d_state.hpp) and the Trail histories, each `slots` words wide.
namespace vecto::core {
class Document;

// What every record of one cache shares.
struct Particle3DCacheLayout final {
  std::uint32_t state_words{}, trail_words{};
  std::int64_t first_frame{};
  double fps{};
  SpatialPoint origin; // The simulation origin the stored positions are relative to.
  Uuid owner;          // The System that was baked.
};

// One baked document frame. `words` holds `rows` rows of `slots` words: the state channels,
// then the Trail history rows.
struct Particle3DCacheFrame final {
  double seconds{};       // Document time of the frame.
  double state_seconds{}; // Time the stored state was simulated to (the last tick's end).
  std::uint32_t slot_count{}, tick{};
  // Artboard space from stored World and Local positions at the frame (the System's
  // placement then), for exports; replay places Local particles by the System's current one.
  SpatialMatrix world_from_world, world_from_local;
  std::vector<std::uint32_t> words;
};

// Frame metadata, read from the index without the payload.
struct Particle3DCacheEntry final {
  double seconds{}, state_seconds{};
  std::uint32_t slot_count{}, tick{};
  SpatialMatrix world_from_world, world_from_local;
  std::uint64_t offset{}, bytes{};
};

class Particle3DCacheFile final {
 public:
  // Reads the header and index; nullopt when the file is missing, partial or corrupt.
  [[nodiscard]] static std::shared_ptr<const Particle3DCacheFile> open(const std::filesystem::path&);
  [[nodiscard]] const Particle3DCacheLayout& layout() const noexcept { return layout_; }
  [[nodiscard]] std::span<const Particle3DCacheEntry> frames() const noexcept { return frames_; }
  [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
  [[nodiscard]] std::uint64_t file_bytes() const noexcept { return file_bytes_; }
  // Words per slot of a record: state channels plus Trail rows.
  [[nodiscard]] std::uint32_t rows() const noexcept { return layout_.state_words + layout_.trail_words; }
  // Decompresses frame `index` into `words` (rows() * slots words, row-major). Blocking disk
  // read; false when the file changed or a block is corrupt.
  [[nodiscard]] bool read(std::size_t index, std::span<std::uint32_t> words) const;
  [[nodiscard]] std::optional<Particle3DCacheFrame> read(std::size_t index) const;

 private:
  std::filesystem::path path_;
  Particle3DCacheLayout layout_;
  std::vector<Particle3DCacheEntry> frames_;
  std::uint64_t file_bytes_{}, file_time_{};
};

// Writes a cache to `<path>.part` and publishes it with a rename on finish(); destroying an
// unfinished writer removes the partial file. Throws std::runtime_error on I/O failure.
class Particle3DCacheWriter final {
 public:
  Particle3DCacheWriter(std::filesystem::path path, Particle3DCacheLayout layout);
  ~Particle3DCacheWriter();
  Particle3DCacheWriter(const Particle3DCacheWriter&) = delete;
  Particle3DCacheWriter& operator=(const Particle3DCacheWriter&) = delete;
  // Frames are appended in document frame order, one per frame from layout.first_frame.
  void add(const Particle3DCacheFrame&);
  void finish();
  [[nodiscard]] std::uint64_t bytes() const noexcept { return written_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::uint64_t written_{};
};

// The opened cache at `path`, shared while its size and modification time stay the same.
[[nodiscard]] std::shared_ptr<const Particle3DCacheFile> open_particle_3d_cache(const std::filesystem::path&);
// Forgets the opened cache at `path` (after Clear or a new bake).
void forget_particle_3d_cache(const std::filesystem::path&);

// Where `system`'s cache lives: the document's bake folder (beside the saved file, else the
// playback disk locations, FxBakeStore), as "particles-<system>.vpc". `existing` returns the
// first folder holding one; otherwise the folder the next bake writes to. Nullopt without a
// cache location.
[[nodiscard]] std::optional<std::filesystem::path> particle_3d_cache_path(const Uuid& document, const Uuid& system,
                                                                          bool existing);

// The retimed cache frame for document frame `frame`, before range handling: Off plays the
// baked frames, Speed adds Offset to the Speed accumulated since the timeline start
// (`speed_at` samples Speed at a document frame), Frame shows Cache Frame.
struct Particle3DCacheTiming final {
  Particle3DCacheRetime retime{Particle3DCacheRetime::off};
  double speed{1}, offset{}, cache_frame{};
  std::int64_t timeline_start{};
};
[[nodiscard]] double particle_3d_cache_time(const Particle3DCacheTiming&, double frame,
                                            const std::function<double(double)>* speed_at = nullptr);
// `cache_frame` inside the `count` baked frames from `first`: Hold clamps, Loop wraps, Hide
// gives nullopt outside them.
[[nodiscard]] std::optional<double> particle_3d_cache_wrap(double cache_frame, std::int64_t first, std::size_t count,
                                                           Particle3DCacheOutside);

// What a frame plays from the cache: the record shown, and the retimed cache frame (document
// frame numbers) whose time the particles are drawn at. `hidden` shows no particles.
struct Particle3DCacheReplay final {
  std::shared_ptr<const Particle3DCacheFile> file;
  std::uint32_t frame{};
  double cache_frame{};
  bool hidden{};
};
// The replay of System `owner` at document `frame` when Use Cache (sampled in `system`) is on
// and its baked cache exists; null otherwise, so the system simulates live.
[[nodiscard]] std::shared_ptr<const Particle3DCacheReplay> particle_3d_cache_replay(
    const Document&, const Uuid& owner, const Particle3DIntent& system, double frame, std::int64_t timeline_start);
} // namespace vecto::core
