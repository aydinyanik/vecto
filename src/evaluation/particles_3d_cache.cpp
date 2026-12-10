#include "vecto/core/particles_3d_cache.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/work_pool.hpp"
#include <zstd.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>

namespace vecto::core {
namespace {
namespace fs = std::filesystem;
constexpr std::array<char, 8> kMagic{'V', 'E', 'C', 'T', 'O', 'P', 'C', '1'};
constexpr std::uint32_t kVersion = 2; // 2: Form state channels (particles-3d.md 7.1).
constexpr std::size_t kOwnerBytes = 40;
// Fixed little-endian header; `index` points at frame_count index entries after the records.
struct FileHeader final {
  std::array<char, 8> magic{};
  std::uint32_t version{}, state_words{}, trail_words{}, frame_count{};
  std::int64_t first_frame{};
  double fps{};
  double origin[3]{};
  std::array<char, kOwnerBytes> owner{};
  std::uint64_t index{};
};
// One index entry per frame; each record starts with `rows` compressed block sizes.
struct IndexEntry final {
  double seconds{}, state_seconds{};
  std::uint32_t slot_count{}, tick{};
  std::uint64_t offset{}, bytes{};
  std::array<double, 16> world_from_world{}, world_from_local{};
};
static_assert(std::is_trivially_copyable_v<FileHeader> && std::is_trivially_copyable_v<IndexEntry>);
constexpr std::uint32_t kMaxRows = 256;

template <class T> bool read_value(std::ifstream& in, T& value) {
  in.read(reinterpret_cast<char*>(&value), sizeof(T));
  return bool(in);
}
template <class T> void write_value(std::ofstream& out, const T& value) {
  out.write(reinterpret_cast<const char*>(&value), sizeof(T));
}
std::uint64_t stamp(const fs::path& path, std::uint64_t& size) {
  std::error_code error;
  size = fs::file_size(path, error);
  if (error) return 0;
  const auto time = fs::last_write_time(path, error);
  return error ? 0 : std::uint64_t(time.time_since_epoch().count());
}
struct Registry final {
  struct Entry final {
    std::uint64_t size{}, time{};
    std::shared_ptr<const Particle3DCacheFile> file;
  };
  std::mutex mutex;
  std::map<fs::path, Entry> files;
};
Registry& registry() {
  static Registry value;
  return value;
}
} // namespace

std::shared_ptr<const Particle3DCacheFile> Particle3DCacheFile::open(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  FileHeader header;
  if (!read_value(in, header) || header.magic != kMagic || header.version != kVersion) return {};
  const auto rows = std::uint64_t(header.state_words) + header.trail_words;
  if (!header.frame_count || !rows || rows > kMaxRows || !(header.fps > 0) || !std::isfinite(header.fps)) return {};
  std::error_code error;
  const auto size = fs::file_size(path, error);
  if (error || header.index > size || (size - header.index) / sizeof(IndexEntry) < header.frame_count) return {};
  auto file = std::make_shared<Particle3DCacheFile>();
  file->path_ = path;
  file->file_bytes_ = size;
  std::uint64_t stamped{};
  file->file_time_ = stamp(path, stamped);
  auto& layout = file->layout_;
  layout.state_words = header.state_words;
  layout.trail_words = header.trail_words;
  layout.first_frame = header.first_frame;
  layout.fps = header.fps;
  layout.origin = {header.origin[0], header.origin[1], header.origin[2]};
  const auto end = std::find(header.owner.begin(), header.owner.end(), '\0');
  layout.owner = Uuid{std::string(header.owner.begin(), end)};
  in.seekg(std::streamoff(header.index));
  file->frames_.reserve(header.frame_count);
  for (std::uint32_t i = 0; i < header.frame_count; ++i) {
    IndexEntry entry;
    if (!read_value(in, entry)) return {};
    if (entry.offset > header.index || entry.bytes > header.index - entry.offset ||
        !std::isfinite(entry.seconds) || !std::isfinite(entry.state_seconds)) return {};
    file->frames_.push_back({entry.seconds, entry.state_seconds, entry.slot_count, entry.tick, {entry.world_from_world},
                             {entry.world_from_local}, entry.offset, entry.bytes});
  }
  return file;
}

bool Particle3DCacheFile::read(std::size_t index, std::span<std::uint32_t> words) const {
  if (index >= frames_.size()) return false;
  const auto& entry = frames_[index];
  const auto count = rows();
  if (words.size() != std::size_t(count) * entry.slot_count) return false;
  if (!entry.slot_count) return true;
  // A new bake replaces the file: an index read from the old one must not decode it.
  std::uint64_t size{};
  if (stamp(path_, size) != file_time_ || size != file_bytes_) return false;
  std::ifstream in(path_, std::ios::binary);
  if (!in) return false;
  in.seekg(std::streamoff(entry.offset));
  std::vector<std::uint32_t> sizes(count);
  in.read(reinterpret_cast<char*>(sizes.data()), std::streamsize(sizes.size() * sizeof(std::uint32_t)));
  std::uint64_t total = std::uint64_t(count) * sizeof(std::uint32_t);
  for (const auto block : sizes) total += block;
  if (!in || total != entry.bytes) return false;
  std::vector<char> blocks(total - std::uint64_t(count) * sizeof(std::uint32_t));
  in.read(blocks.data(), std::streamsize(blocks.size()));
  if (!in) return false;
  std::vector<std::size_t> starts(count);
  for (std::size_t row = 1; row < count; ++row) starts[row] = starts[row - 1] + sizes[row - 1];
  std::vector<char> failed(count);
  const auto row_bytes = std::size_t(entry.slot_count) * sizeof(std::uint32_t);
  // Rows decompress independently, so a million-particle record decodes on every core.
  parallel_work(count, std::size_t(count) * entry.slot_count, [&](std::size_t row) {
    auto* target = words.data() + row * entry.slot_count;
    const auto result = ZSTD_decompress(target, row_bytes, blocks.data() + starts[row], sizes[row]);
    failed[row] = ZSTD_isError(result) || result != row_bytes;
  });
  return std::ranges::none_of(failed, [](char value) { return value != 0; });
}

std::optional<Particle3DCacheFrame> Particle3DCacheFile::read(std::size_t index) const {
  if (index >= frames_.size()) return std::nullopt;
  const auto& entry = frames_[index];
  Particle3DCacheFrame frame{entry.seconds, entry.state_seconds, entry.slot_count, entry.tick, entry.world_from_world,
                            entry.world_from_local, {}};
  frame.words.resize(std::size_t(rows()) * entry.slot_count);
  if (!read(index, frame.words)) return std::nullopt;
  return frame;
}

struct Particle3DCacheWriter::Impl final {
  fs::path path, part;
  Particle3DCacheLayout layout;
  std::ofstream out;
  std::vector<IndexEntry> index;
  bool finished{};
};

Particle3DCacheWriter::Particle3DCacheWriter(fs::path path, Particle3DCacheLayout layout)
    : impl_(std::make_unique<Impl>()) {
  const auto rows = std::uint64_t(layout.state_words) + layout.trail_words;
  if (!rows || rows > kMaxRows || !(layout.fps > 0)) throw std::runtime_error("Invalid 3D particle cache layout");
  impl_->path = std::move(path);
  impl_->part = impl_->path;
  impl_->part += ".part";
  impl_->layout = std::move(layout);
  std::error_code error;
  fs::create_directories(impl_->path.parent_path(), error);
  impl_->out.open(impl_->part, std::ios::binary | std::ios::trunc);
  if (!impl_->out) throw std::runtime_error("Cannot write the 3D particle cache file");
  write_value(impl_->out, FileHeader{}); // Rewritten by finish().
  written_ = sizeof(FileHeader);
}

Particle3DCacheWriter::~Particle3DCacheWriter() {
  if (impl_->finished) return;
  impl_->out.close();
  std::error_code error;
  fs::remove(impl_->part, error);
}

void Particle3DCacheWriter::add(const Particle3DCacheFrame& frame) {
  const auto rows = std::size_t(impl_->layout.state_words) + impl_->layout.trail_words;
  if (frame.words.size() != rows * frame.slot_count) throw std::runtime_error("3D particle cache record has the wrong size");
  std::vector<std::vector<char>> blocks(rows);
  std::vector<std::uint32_t> sizes(rows);
  std::vector<char> failed(rows);
  const auto row_bytes = std::size_t(frame.slot_count) * sizeof(std::uint32_t);
  parallel_work(rows, rows * frame.slot_count, [&](std::size_t row) {
    auto& block = blocks[row];
    block.resize(ZSTD_compressBound(row_bytes));
    const auto result = ZSTD_compress(block.data(), block.size(), frame.words.data() + row * frame.slot_count, row_bytes, 1);
    failed[row] = ZSTD_isError(result) || result > UINT32_MAX;
    if (!failed[row]) {
      block.resize(result);
      sizes[row] = std::uint32_t(result);
    }
  });
  if (std::ranges::any_of(failed, [](char value) { return value != 0; }))
    throw std::runtime_error("3D particle cache compression failed");
  IndexEntry entry{frame.seconds, frame.state_seconds, frame.slot_count, frame.tick, written_, 0,
                   frame.world_from_world.m, frame.world_from_local.m};
  impl_->out.write(reinterpret_cast<const char*>(sizes.data()), std::streamsize(rows * sizeof(std::uint32_t)));
  entry.bytes = rows * sizeof(std::uint32_t);
  for (const auto& block : blocks) {
    impl_->out.write(block.data(), std::streamsize(block.size()));
    entry.bytes += block.size();
  }
  if (!impl_->out) throw std::runtime_error("Writing the 3D particle cache failed; check free disk space");
  written_ += entry.bytes;
  impl_->index.push_back(entry);
}

void Particle3DCacheWriter::finish() {
  if (impl_->index.empty()) throw std::runtime_error("The 3D particle cache has no frames");
  FileHeader header;
  header.magic = kMagic;
  header.version = kVersion;
  header.state_words = impl_->layout.state_words;
  header.trail_words = impl_->layout.trail_words;
  header.frame_count = std::uint32_t(impl_->index.size());
  header.first_frame = impl_->layout.first_frame;
  header.fps = impl_->layout.fps;
  header.origin[0] = impl_->layout.origin.x;
  header.origin[1] = impl_->layout.origin.y;
  header.origin[2] = impl_->layout.origin.z;
  const auto owner = impl_->layout.owner.text();
  std::copy_n(owner.begin(), std::min(owner.size(), kOwnerBytes - 1), header.owner.begin());
  header.index = written_;
  for (const auto& entry : impl_->index) write_value(impl_->out, entry);
  impl_->out.seekp(0);
  write_value(impl_->out, header);
  impl_->out.close();
  if (!impl_->out) throw std::runtime_error("Writing the 3D particle cache failed; check free disk space");
  forget_particle_3d_cache(impl_->path);
  std::error_code error;
  fs::rename(impl_->part, impl_->path, error);
  if (error) {
    fs::remove(impl_->part, error);
    throw std::runtime_error("Cannot publish the 3D particle cache file");
  }
  written_ += impl_->index.size() * sizeof(IndexEntry);
  impl_->finished = true;
}

std::shared_ptr<const Particle3DCacheFile> open_particle_3d_cache(const fs::path& path) {
  std::uint64_t size{};
  const auto time = stamp(path, size);
  auto& files = registry();
  std::lock_guard lock(files.mutex);
  if (!time) {
    files.files.erase(path);
    return {};
  }
  auto& entry = files.files[path];
  if (entry.file && entry.size == size && entry.time == time) return entry.file;
  entry = {size, time, Particle3DCacheFile::open(path)};
  return entry.file;
}

void forget_particle_3d_cache(const fs::path& path) {
  auto& files = registry();
  std::lock_guard lock(files.mutex);
  files.files.erase(path);
}

std::optional<fs::path> particle_3d_cache_path(const Uuid& document, const Uuid& system, bool existing) {
  const auto folders = FxBakeStore::instance().document_folders(document);
  if (folders.empty()) return std::nullopt;
  const auto name = "particles-" + system.text() + ".vpc";
  if (existing) {
    for (const auto& folder : folders) {
      auto path = fs::path(std::u8string(folder.begin(), folder.end())) / name;
      std::error_code error;
      if (fs::is_regular_file(path, error)) return path;
    }
  }
  return fs::path(std::u8string(folders.front().begin(), folders.front().end())) / name;
}

double particle_3d_cache_time(const Particle3DCacheTiming& timing, double frame,
                              const std::function<double(double)>* speed_at) {
  switch (timing.retime) {
    case Particle3DCacheRetime::off: return frame;
    case Particle3DCacheRetime::frame: return timing.cache_frame;
    case Particle3DCacheRetime::speed: break;
  }
  const auto start = double(timing.timeline_start);
  if (!speed_at) return start + timing.offset + timing.speed * (frame - start);
  // Animated Speed: the sum of the speed of every whole frame since the start, plus the
  // current frame's share of the fraction. Bounded so a far frame cannot stall evaluation.
  constexpr double kFrames = 1'000'000;
  const double span = std::clamp(frame - start, -kFrames, kFrames);
  const double direction = span < 0 ? -1 : 1;
  const auto whole = std::floor(std::abs(span));
  double sum = 0;
  for (double step = 0; step < whole; ++step) {
    const auto at = direction > 0 ? start + step : start - step - 1;
    sum += (*speed_at)(at);
  }
  const auto fraction = std::abs(span) - whole;
  if (fraction > 0) sum += fraction * (*speed_at)(direction > 0 ? start + whole : start - whole - 1);
  return start + timing.offset + direction * sum;
}

std::optional<double> particle_3d_cache_wrap(double cache_frame, std::int64_t first, std::size_t count,
                                             Particle3DCacheOutside outside) {
  if (!count || !std::isfinite(cache_frame)) return std::nullopt;
  const auto low = double(first), high = double(first) + double(count - 1);
  if (cache_frame >= low && cache_frame <= high) return cache_frame;
  switch (outside) {
    case Particle3DCacheOutside::hold: return std::clamp(cache_frame, low, high);
    case Particle3DCacheOutside::hide: return std::nullopt;
    case Particle3DCacheOutside::loop: break;
  }
  const auto period = double(count);
  return low + (cache_frame - low) - period * std::floor((cache_frame - low) / period);
}
std::shared_ptr<const Particle3DCacheReplay> particle_3d_cache_replay(const Document& document, const Uuid& owner,
    const Particle3DIntent& system, double frame, std::int64_t timeline_start) {
  if (!system.cache || system.role != Particle3DRole::system) return {};
  const auto path = particle_3d_cache_path(document.id(), owner, true);
  if (!path) return {};
  auto file = open_particle_3d_cache(*path);
  if (!file || file->layout().owner != owner || file->frames().empty()) return {};
  const Particle3DCacheTiming timing{system.cache_retime, system.cache_speed, system.cache_offset, system.cache_frame,
                                     timeline_start};
  const auto* track = document.find_raw_only_animation_track(owner, "particles3d.cache_speed");
  const std::function<double(double)> speed_at = [&](double at) {
    const auto value = sample_track(*track, at);
    const auto* number = value ? std::get_if<double>(&*value) : nullptr;
    return number ? std::clamp(*number, 0.0, 10.0) : system.cache_speed;
  };
  const bool animated = system.cache_retime == Particle3DCacheRetime::speed && track && track->enabled && !track->keys.empty();
  auto replay = std::make_shared<Particle3DCacheReplay>();
  const auto count = file->frames().size();
  const auto wrapped = particle_3d_cache_wrap(particle_3d_cache_time(timing, frame, animated ? &speed_at : nullptr),
                                              file->layout().first_frame, count,
                                              system.cache_retime == Particle3DCacheRetime::off ? Particle3DCacheOutside::hide
                                                                                                : system.cache_outside);
  replay->file = std::move(file);
  if (!wrapped) {
    replay->hidden = true;
    return replay;
  }
  replay->cache_frame = *wrapped;
  const auto index = std::floor(*wrapped) - double(replay->file->layout().first_frame);
  replay->frame = std::uint32_t(std::clamp(index, 0.0, double(count - 1)));
  return replay;
}
} // namespace vecto::core
