#include "optical_flow_disk_cache.hpp"
#include "vecto/core/playback_cache.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <system_error>
namespace vecto::core {
namespace {
namespace fs = std::filesystem;
constexpr std::uint32_t kMagic = 0x43464f56; // "VOFC"
constexpr std::uint32_t kVersion = 2;
constexpr std::uintmax_t kFolderBytes = std::uintmax_t(4) << 30;
constexpr std::uint64_t kMaxBlob = std::uint64_t(64) << 20;
std::uint64_t fnv(std::uint64_t hash, const void* data, std::size_t size) {
  const auto* bytes = static_cast<const unsigned char*>(data);
  for (std::size_t i = 0; i < size; ++i) { hash ^= bytes[i]; hash *= 0x100000001b3ULL; }
  return hash;
}
template <class T> std::uint64_t fnv(std::uint64_t hash, const T& value) { return fnv(hash, &value, sizeof(T)); }
template <class T> void put(std::ofstream& out, const T& value) { out.write(reinterpret_cast<const char*>(&value), sizeof(T)); }
template <class T> bool take(std::ifstream& in, T& value) { return bool(in.read(reinterpret_cast<char*>(&value), sizeof(T))); }
} // namespace
std::optional<fs::path> optical_flow_cache_file(const OpticalFlowAnalysisKey& key) {
  if (key.media.empty()) return std::nullopt;
  const auto preferences = PlaybackCache::instance().preferences();
  if (!preferences.disk_enabled || preferences.locations.empty() || preferences.locations.front().path.empty()) return std::nullopt;
  std::uint64_t hash = 0xcbf29ce484222325ULL;
  hash = fnv(hash, key.media.data(), key.media.size());
  hash = fnv(hash, key.estimate.quality); hash = fnv(hash, key.estimate.smoothness); hash = fnv(hash, key.max_side);
  hash = fnv(hash, key.source_in); hash = fnv(hash, key.source_out); hash = fnv(hash, key.accumulated);
  if (key.accumulated) { hash = fnv(hash, key.reference_frame); hash = fnv(hash, key.drift_interval); }
  char name[32];
  std::snprintf(name, sizeof(name), "%016llx.vof", static_cast<unsigned long long>(hash));
  // Inside the playback cache's own folder of that location, beside its records.
  const auto& root = preferences.locations.front().path;
  return fs::path(std::u8string(root.begin(), root.end())) / "vecto-playback-cache-v1" / "optical-flow" / name;
}
bool load_optical_flow_cache(const fs::path& file, std::vector<OpticalFlowRecord>& records) {
  std::ifstream in(file, std::ios::binary);
  std::uint32_t magic{}, version{};
  std::uint64_t blobs{}, count{};
  if (!in || !take(in, magic) || !take(in, version) || magic != kMagic || version != kVersion || !take(in, blobs) || blobs > (1U << 24))
    return false;
  std::vector<std::shared_ptr<const std::string>> encoded;
  encoded.reserve(std::size_t(blobs));
  for (std::uint64_t i = 0; i < blobs; ++i) {
    std::uint64_t size{};
    if (!take(in, size) || size > kMaxBlob) return false;
    std::string data(std::size_t(size), '\0');
    if (!in.read(data.data(), std::streamsize(size))) return false;
    encoded.push_back(std::make_shared<const std::string>(std::move(data)));
  }
  if (!take(in, count) || count > (1U << 24)) return false;
  std::vector<OpticalFlowRecord> loaded;
  loaded.reserve(std::size_t(count));
  for (std::uint64_t i = 0; i < count; ++i) {
    OpticalFlowRecord record;
    std::uint64_t blob{};
    if (!take(in, record.begin) || !take(in, record.end) || !take(in, blob) || blob >= encoded.size() ||
        !(record.end > record.begin) || (!loaded.empty() && record.begin < loaded.back().begin)) return false;
    record.encoded = encoded[std::size_t(blob)];
    loaded.push_back(std::move(record));
  }
  records = std::move(loaded);
  std::error_code ignored;
  fs::last_write_time(file, fs::file_time_type::clock::now(), ignored); // recently used
  return true;
}
void save_optical_flow_cache(const fs::path& file, const std::vector<OpticalFlowRecord>& records) noexcept {
  try {
    const auto folder = file.parent_path();
    fs::create_directories(folder);
    std::map<const std::string*, std::uint64_t> index;
    std::vector<const std::string*> blobs;
    for (const auto& record : records)
      if (index.emplace(record.encoded.get(), blobs.size()).second) blobs.push_back(record.encoded.get());
    auto temporary = file; temporary += ".tmp";
    {
      std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
      put(out, kMagic); put(out, kVersion); put(out, std::uint64_t(blobs.size()));
      for (const auto* blob : blobs) { put(out, std::uint64_t(blob->size())); out.write(blob->data(), std::streamsize(blob->size())); }
      put(out, std::uint64_t(records.size()));
      for (const auto& record : records) { put(out, record.begin); put(out, record.end); put(out, index.at(record.encoded.get())); }
      if (!out) { std::error_code ignored; fs::remove(temporary, ignored); return; }
    }
    fs::rename(temporary, file);
    // Oldest-first eviction keeps the folder bounded.
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    std::uintmax_t total{};
    for (const auto& entry : fs::directory_iterator(folder))
      if (entry.is_regular_file() && entry.path().extension() == ".vof") {
        total += entry.file_size(); files.emplace_back(entry.last_write_time(), entry.path());
      }
    std::ranges::sort(files, {}, &decltype(files)::value_type::first);
    for (const auto& [time, path] : files) {
      if (total <= kFolderBytes) break;
      if (path == file) continue;
      std::error_code error;
      const auto size = fs::file_size(path, error);
      if (!error && fs::remove(path, error)) total -= size;
    }
  } catch (...) {
    // Disk caching is optional; the analysis stays in memory.
  }
}
} // namespace vecto::core
