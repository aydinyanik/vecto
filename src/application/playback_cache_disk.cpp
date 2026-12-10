#include "playback_cache_internal.hpp"
#include "half_plane_codec.hpp"
#include "vecto/core/page_backed_memory.hpp"
#include <zstd.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <fstream>
#include <limits>
#include <shared_mutex>

namespace vecto::core {
namespace {
namespace fs = std::filesystem;
constexpr std::string_view directory_name = "vecto-playback-cache-v1";
constexpr std::uint64_t maximum_record = 1ULL << 30;
struct Header {
  std::array<char, 8> magic{'V','E','C','T','O','P','C','2'}; // 2: zstd byte planes
  std::uint64_t raw{}, encoded{}, checksum{};
  std::uint32_t width{}, height{}, stride{}, key_size{};
};
std::uint64_t checksum(std::span<const std::byte> bytes) {
  std::uint64_t result = 1469598103934665603ULL;
  for (auto byte : bytes) { result ^= std::to_integer<unsigned char>(byte); result *= 1099511628211ULL; }
  return result;
}
bool header_valid(const Header& h) {
  return h.magic == Header{}.magic && h.width && h.height && h.width <= 32768 && h.height <= 32768 &&
      h.stride == std::uint64_t(h.width)*8 && h.raw == std::uint64_t(h.stride)*h.height &&
      h.raw <= maximum_record && h.encoded && h.encoded <= ZSTD_compressBound(maximum_record) && h.key_size < 16384;
}
fs::path owned(const std::string& path) { return fs::path(std::u8string(path.begin(), path.end())) / directory_name; }
bool managed(const fs::path& file) { return file.extension() == ".vpc" || file.extension() == ".part"; }
}

std::string PlaybackCache::configure(const PlaybackCachePreferences& requested, bool validate_locations) {
  if (unsigned(requested.mode) > unsigned(PlaybackCacheMode::full_frames)) return "Invalid playback cache mode.";
  if ((requested.ram_limit && requested.ram_limit < (16ULL << 20)) ||
      (requested.gpu_limit && requested.gpu_limit < (16ULL << 20))) return "Memory limits must be at least 16 MiB.";
  auto preferences = requested;
  std::lock_guard io(impl_->io_mutex); // drains earlier filesystem work before replacing roots
  std::unordered_set<std::string> roots;
  for (auto& location : preferences.locations) {
    if (location.path.empty() || location.quota < (16ULL << 20)) return "Choose a cache folder and a quota of at least 16 MiB.";
    // Startup keeps unavailable saved roots visible. Apply validates the whole
    // proposed pool atomically; a runtime outage remains a memory-only miss.
    if (!validate_locations) {
      try { if (!fs::is_symlink(owned(location.path))) fs::create_directories(owned(location.path)); } catch (const fs::filesystem_error&) {}
      continue;
    }
    try {
      auto root = fs::weakly_canonical(fs::absolute(fs::path(std::u8string(location.path.begin(), location.path.end()))));
      location.path = root.string();
      if (!roots.insert(location.path).second) return "Cache locations must be different folders.";
      const auto folder = owned(location.path);
      if (fs::is_symlink(folder)) return "The application cache directory cannot be a symbolic link.";
      fs::create_directories(folder);
      auto probe = folder / (impl_->namespace_id + ".part");
      { std::ofstream stream(probe, std::ios::binary | std::ios::trunc); stream.put('V'); stream.flush();
        if (!stream) return "Cannot write cache location: " + location.path; }
      fs::remove(probe);
      if (!fs::space(folder).available) return "Cache location has no available space: " + location.path;
    } catch (const fs::filesystem_error& error) { return "Cache location unavailable: " + location.path + ". " + error.code().message(); }
  }
  {
    std::lock_guard lock(impl_->mutex);
    if (!validate_locations) {
      preferences.mode = impl_->preferences.mode; preferences.high_quality = impl_->preferences.high_quality;
      preferences.resolution = impl_->preferences.resolution;
    }
    // A timeline cache control like High Quality; changing it never clears frames.
    preferences.fill_during_playback = impl_->preferences.fill_during_playback;
    if (impl_->preferences == preferences) return {};
    ++impl_->disk_generation;
    clear(); impl_->preferences = std::move(preferences); impl_->resolve_budgets();
    for (const auto& [id, weak] : impl_->sessions) if (auto session = weak.lock()) session->idle_suspended = false;
    impl_->make_room(0, 0);
  }
  impl_->scan_disk();
  return {};
}
void PlaybackCache::set_fill_during_playback(bool enabled) {
  // Scheduling only: completed frames stay valid either way.
  std::lock_guard lock(impl_->mutex); impl_->preferences.fill_during_playback = enabled;
}
void PlaybackCache::Impl::scan_disk() {
  // I/O runs under io_mutex, never the foreground metadata lock. Charge the
  // bounded index before reading directory entries/keys into it.
  PlaybackCachePreferences config;
  std::uint64_t allowance;
  { std::lock_guard lock(mutex); config = preferences; allowance = std::min<std::uint64_t>(8ULL << 20, metrics.ram_limit / 32); }
  auto charge = PlaybackCache::instance().reserve(allowance, false);
  std::unordered_map<std::string, DiskEntry> found;
  std::vector<PlaybackLocationUsage> locations;
  std::uint64_t total{}, metadata{}, serial{};
  for (const auto& location : config.locations) {
    PlaybackLocationUsage item{location.path};
    try {
      const auto folder = owned(location.path);
      item.free = fs::space(folder).available;
      for (const auto& file : fs::directory_iterator(folder)) {
        if (!file.is_regular_file() || !managed(file.path())) continue;
        if (file.path().extension() == ".part") { std::error_code ignored; fs::remove(file.path(), ignored); continue; }
        const auto bytes = file.file_size(); item.used += bytes;
        // Only our process namespace has validated dependency identities. Older
        // records still count towards quota and are eligible for pool eviction.
        if (!file.path().filename().string().starts_with(namespace_id + "-")) continue;
        std::ifstream input(file.path(), std::ios::binary); Header header;
        input.read(reinterpret_cast<char*>(&header), sizeof(header));
        if (!input || !header_valid(header) || bytes != sizeof(header) + header.key_size + header.encoded) continue;
        std::string key(header.key_size, '\0'); input.read(key.data(), key.size());
        const auto cost = key.capacity() + file.path().native().size() * sizeof(fs::path::value_type) + 256;
        if (input && charge && metadata + cost <= allowance) { found[key] = {file.path(), bytes, header.raw, ++serial}; metadata += cost; }
      }
    } catch (const fs::filesystem_error& error) { item.error = error.code().message(); }
    total += item.used; locations.push_back(std::move(item));
  }
  std::lock_guard lock(mutex);
  disk = std::move(found); usage = std::move(locations); metrics.disk_bytes = total;
  disk_accounting = std::move(charge);
  disk_metadata = metadata; disk_allowance = disk_accounting ? allowance : 0;
  ++metrics.revision;
}
void PlaybackCache::Impl::write_disk(const std::string& key, const PlaybackFrameKey& frame,
    const PlaybackPixels& pixels, std::uint64_t generation) {
  if (pixels.bytes.empty() || pixels.bytes.size() > maximum_record) return;
  const auto encoded = encode_half_planes(pixels.bytes);
  Header header; header.raw = pixels.bytes.size(); header.encoded = encoded.size();
  header.checksum = checksum(pixels.bytes); header.width = pixels.width; header.height = pixels.height;
  header.stride = pixels.row_bytes; header.key_size = static_cast<std::uint32_t>(key.size());
  if (!header_valid(header)) return;
  const auto bytes = sizeof(header) + key.size() + encoded.size();
  std::lock_guard io(io_mutex);
  if (generation != disk_generation || !PlaybackCache::instance().valid(frame)) return;
  PlaybackCachePreferences config;
  { std::lock_guard lock(mutex); config = preferences; if (disk.contains(key)) return; }
  if (!config.disk_enabled) return;
  // Try the entire ordered pool before evicting anything.
  for (int pass = 0; pass < 2; ++pass) for (const auto& location : config.locations) {
    if (bytes > location.quota) continue;
    try {
      const auto folder = owned(location.path);
      // The scan's tracked usage avoids listing the whole folder for every record;
      // only an eviction pass recounts it from the directory.
      std::uint64_t used{};
      if (pass == 0) {
        std::lock_guard lock(mutex);
        for (const auto& entry : usage) if (entry.path == location.path) used = entry.used;
      } else for (const auto& file : fs::directory_iterator(folder)) if (file.is_regular_file() && managed(file.path())) {
        used += file.file_size();
      }
      auto free = fs::space(folder).available;
      if (pass == 1 && (used + bytes > location.quota || free < bytes)) {
        // Bounded eviction batches, including old sessions whose files have no
        // in-memory index. A large configured folder never becomes a RAM list.
        while (used + bytes > location.quota || free < bytes) {
          std::vector<std::pair<fs::file_time_type, fs::path>> oldest;
          oldest.reserve(64);
          for (const auto& file : fs::directory_iterator(folder)) if (file.is_regular_file() && managed(file.path())) {
            const auto time = file.last_write_time();
            if (oldest.size() < 64) oldest.emplace_back(time, file.path());
            else { auto newest = std::ranges::max_element(oldest, {}, &decltype(oldest)::value_type::first);
              if (time < newest->first) *newest = {time, file.path()}; }
          }
          if (oldest.empty()) break;
          std::ranges::sort(oldest, {}, &decltype(oldest)::value_type::first);
          for (const auto& [time, file] : oldest) {
          if (used + bytes <= location.quota && free >= bytes) break;
          const auto size = fs::file_size(file); fs::remove(file); used -= size; free += size;
          std::lock_guard lock(mutex);
          std::erase_if(disk, [&](const auto& entry) {
            if (entry.second.file != file) return false;
            disk_metadata -= entry.first.capacity() + entry.second.file.native().size() * sizeof(fs::path::value_type) + 256; return true;
          }); ++metrics.evictions;
          }
        }
      }
      if (used + bytes > location.quota || free < bytes) continue;
      std::uint64_t serial;
      { std::lock_guard lock(mutex); serial = ++sequence; }
      auto target = folder / (namespace_id + "-" + std::to_string(serial) + ".vpc");
      auto temporary = target; temporary.replace_extension(".part");
      { std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(&header), sizeof(header)); output.write(key.data(), key.size());
        output.write(reinterpret_cast<const char*>(encoded.data()), encoded.size()); output.flush();
        if (!output) { output.close(); fs::remove(temporary); continue; } }
      if (generation != disk_generation || !PlaybackCache::instance().valid(frame)) { fs::remove(temporary); return; }
      fs::rename(temporary, target);
      bool stale{};
      {
        std::lock_guard lock(mutex);
        // An invalidation can land between the check above and the rename. Recheck under
        // the index mutex (in memory only; it is recursive) so a dropped frame stays out.
        stale = generation != disk_generation || !PlaybackCache::instance().valid(frame);
        if (!stale) {
          // Index capacity is charged by scan_disk; old records remain quota-owned
          // even when their lookup metadata is evicted.
          if (disk_accounting) {
            const auto cost = key.capacity() + target.native().size() * sizeof(fs::path::value_type) + 256;
            while (!disk.empty() && disk_metadata + cost > disk_allowance) {
              const auto victim = std::ranges::min_element(disk, {}, [](const auto& e) { return e.second.use; });
              disk_metadata -= victim->first.capacity() + victim->second.file.native().size() * sizeof(fs::path::value_type) + 256;
              disk.erase(victim);
            }
            if (disk_metadata + cost <= disk_allowance) {
              disk[key] = {target, bytes, header.raw, ++sequence}; disk_metadata += cost;
              ++metrics.backing_revision;
            }
          }
          for (auto& entry : usage) if (entry.path == location.path) { entry.used = used + bytes; entry.free = free - bytes; entry.error.clear(); }
          metrics.disk_bytes = 0; for (const auto& entry : usage) metrics.disk_bytes += entry.used;
          ++metrics.disk_writes; ++metrics.revision;
        }
      }
      if (stale) { std::error_code ignored; fs::remove(target, ignored); }
      return;
    } catch (const fs::filesystem_error& error) {
      std::lock_guard lock(mutex);
      for (auto& entry : usage) if (entry.path == location.path) entry.error = error.code().message();
    }
  }
}
std::shared_ptr<PlaybackPixels> PlaybackCache::Impl::read_disk(const std::string& key, std::uint64_t generation) {
  // Records are immutable once renamed into place: playback look-ahead reads them concurrently.
  std::shared_lock io(io_mutex);
  if (generation != disk_generation) return {};
  DiskEntry entry;
  { std::lock_guard lock(mutex); const auto found = disk.find(key); if (found == disk.end()) return {}; entry = found->second; }
  std::ifstream input(entry.file, std::ios::binary); Header header;
  input.read(reinterpret_cast<char*>(&header), sizeof(header));
  if (!input || !header_valid(header) || header.raw != entry.raw || entry.bytes != sizeof(header) + header.key_size + header.encoded) return {};
  std::string stored(header.key_size, '\0'); input.read(stored.data(), stored.size());
  if (stored != key) return {};
  auto encoded = page_backed_bytes(header.encoded); input.read(reinterpret_cast<char*>(encoded.data()), encoded.size());
  if (!input) return {};
  auto result = std::make_shared<PlaybackPixels>(); result->width = header.width; result->height = header.height;
  result->row_bytes = header.stride; result->allocate(header.raw);
  if (!decode_half_planes(encoded, result->bytes) || checksum(result->bytes) != header.checksum) return {};
  { std::lock_guard lock(mutex); ++metrics.disk_hits; if (auto it = disk.find(key); it != disk.end()) it->second.use = ++sequence; }
  std::error_code ignored; fs::last_write_time(entry.file, fs::file_time_type::clock::now(), ignored);
  return result;
}
std::uint64_t PlaybackCache::disk_ticket() const { return impl_->disk_generation; }
bool PlaybackCache::has_backing(const std::string& key, const PlaybackFrameKey& frame) const {
  std::lock_guard lock(impl_->mutex);
  return valid(frame) && (impl_->entries.contains(key + ":decoded") || impl_->disk.contains(key));
}
void PlaybackCache::write_pixels(std::string key, PlaybackFrameKey frame,
    std::shared_ptr<const PlaybackPixels> pixels, std::shared_ptr<void> staging, std::uint64_t generation,
    std::function<void(bool)> finished) {
  if (!staging || !valid(frame) || generation != impl_->disk_generation) { if (finished) finished(false); return; }
  enqueue([this, key = std::move(key), frame = std::move(frame), pixels = std::move(pixels), staging = std::move(staging),
           generation, finished = std::move(finished)] {
    try {
      if (valid(frame) && generation == impl_->disk_generation) impl_->write_disk(key, frame, *pixels, generation);
    } catch (const std::exception&) { if (finished) finished(false); return; }
    if (finished) finished(has_backing(key, frame));
  });
}
void PlaybackCache::request_pixels(const std::string& key, const PlaybackFrameKey& frame) {
  std::lock_guard lock(impl_->mutex);
  if (!valid(frame) || !impl_->preferences.disk_enabled || !impl_->disk.contains(key) || impl_->pending_reads.contains(key)) return;
  const auto entry = impl_->disk.at(key);
  // The worker validates these indexed sizes again before allocating a payload.
  auto staging = reserve(entry.raw + entry.bytes + 4096);
  if (!staging) return;
  impl_->pending_reads.insert(key);
  const auto generation = impl_->disk_generation.load();
  enqueue([this, key, frame, staging = std::move(staging), generation]() mutable {
    auto pixels = impl_->read_disk(key, generation);
    if (pixels && valid(frame) && generation == impl_->disk_generation) {
      staging.reset();
      (void)retain(key + ":decoded", frame, PlaybackCacheKind::pixels, pixels, {pixels->allocation()});
    }
    std::lock_guard done(impl_->mutex); impl_->pending_reads.erase(key);
    if (!pixels) {
      if (auto it = impl_->disk.find(key); it != impl_->disk.end()) {
        impl_->disk_metadata -= it->first.capacity() + it->second.file.native().size() * sizeof(fs::path::value_type) + 256;
        impl_->disk.erase(it);
      }
      ++impl_->metrics.revision;
    }
  }, true);
}
void PlaybackCache::clear_disk(std::optional<std::string> root) {
  ++impl_->disk_generation;
  std::lock_guard io(impl_->io_mutex);
  const auto config = preferences();
  for (const auto& location : config.locations) if (!root || location.path == *root) {
    try {
      for (const auto& file : fs::directory_iterator(owned(location.path)))
        if (file.is_regular_file() && managed(file.path())) fs::remove(file.path());
    } catch (const fs::filesystem_error&) { /* reflected in the subsequent location status */ }
  }
  if (!root) { impl_->scan_disk(); return; }
  // Only this root changed: drop its index entries and recount. A full rescan would put
  // back other roots' records that the index dropped on purpose.
  std::optional<fs::path> folder;
  std::optional<std::uint64_t> available;
  std::string failure;
  try {
    folder = owned(*root);
    available = fs::space(*folder).available;
  } catch (const fs::filesystem_error& error) { failure = error.code().message(); }
  std::lock_guard lock(impl_->mutex);
  if (folder)
    std::erase_if(impl_->disk, [&](const auto& entry) {
      if (entry.second.file.parent_path() != *folder) return false;
      impl_->disk_metadata -= entry.first.capacity() + entry.second.file.native().size() * sizeof(fs::path::value_type) + 256;
      return true;
    });
  impl_->metrics.disk_bytes = 0;
  for (auto& entry : impl_->usage) {
    if (entry.path == *root) {
      entry.used = 0;
      if (available) entry.free = *available;
      entry.error = failure;
    }
    impl_->metrics.disk_bytes += entry.used;
  }
  ++impl_->metrics.revision;
}
} // namespace vecto::core
