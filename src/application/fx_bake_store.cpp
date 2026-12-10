#include "vecto/core/fx_bake.hpp"
#include "half_plane_codec.hpp"
#include "vecto/core/playback_cache.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <list>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>

namespace vecto::core {
namespace {
namespace fs = std::filesystem;
constexpr std::string_view directory_name = "vecto-fx-bake-v1";
constexpr std::size_t read_ahead = 6;
constexpr std::uint64_t ram_budget = 1ULL << 30;
// Platform-local derived data: a fixed binary header, then the encoded raster.
struct FileHeader final {
  std::array<char, 8> magic{'V', 'E', 'C', 'T', 'O', 'F', 'B', '1'};
  std::uint32_t format{}, width{}, height{}, row_bytes{};
  std::int64_t frame{};
  std::uint64_t fingerprint_low{}, fingerprint_high{};
  double x{}, y{}, w{}, h{}, scale{};
  std::uint64_t raw{}, encoded{}, checksum{};
};
std::uint64_t checksum(std::span<const std::byte> bytes) {
  std::uint64_t result = 1469598103934665603ULL;
  for (auto byte : bytes) { result ^= std::to_integer<unsigned char>(byte); result *= 1099511628211ULL; }
  return result;
}
bool header_valid(const FileHeader& h) {
  return h.magic == FileHeader{}.magic && h.width && h.height && h.width <= 32768 && h.height <= 32768 &&
      h.row_bytes == std::uint64_t(h.width) * 8 && h.raw == std::uint64_t(h.row_bytes) * h.height &&
      h.encoded && h.format <= static_cast<std::uint32_t>(FxBakerFormat::compact) && h.scale > 0 && h.w > 0 && h.h > 0;
}
std::mutex codec_mutex;
FxBakeCompactCodec codec;
FxBakeCompactCodec compact_codec() { std::lock_guard lock(codec_mutex); return codec; }
fs::path path_of(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
std::string folder_name(const FxBakeAddress& address) { return address.owner.text() + "-" + address.baker.text(); }
FxBakeFrameInfo info_of(const FileHeader& h, std::uint64_t disk_bytes) {
  return {{h.fingerprint_low, h.fingerprint_high}, static_cast<FxBakerFormat>(h.format), {h.x, h.y, h.w, h.h}, h.scale,
          h.width, h.height, disk_bytes};
}
std::optional<FileHeader> read_header(std::ifstream& input) {
  FileHeader header;
  input.read(reinterpret_cast<char*>(&header), sizeof header);
  if (!input || !header_valid(header)) return std::nullopt;
  return header;
}
} // namespace

struct FxBakeStore::Impl final {
  struct Stored { FxBakeFrameInfo info; fs::path file; };
  struct Index { bool scanned{}; std::map<std::int64_t, Stored> frames; };
  struct Resident { FxBakeHandle handle; std::shared_ptr<const FxBakedFrame> pixels; };
  std::mutex mutex;
  std::optional<std::string> test_root;
  std::map<FxBakeAddress, Index> indices;
  std::list<Resident> resident;  // most recent first
  std::map<fs::path, std::uint64_t> root_usage;  // bake bytes per location, counted once
  std::uint64_t resident_bytes{};
  std::set<std::pair<FxBakeAddress, std::int64_t>> loading;
  std::atomic<std::uint64_t> generation{1};
  std::condition_variable_any wake;
  std::deque<FxBakeHandle> ahead;
  std::jthread reader;
  // Saved documents bake into "<name> Bakes" beside their file; earlier folders of the
  // same document (before a Save As) stay readable this session.
  std::map<std::string, fs::path> projects;  // by document id
  std::map<std::string, std::vector<fs::path>> earlier;
  std::jthread migration;  // moves cache-stored frames into a new project folder
  // One Baker's folders in lookup order. Only the first is written: the project folder
  // (no quota), else the cache locations (each with its own bake allowance).
  struct Place final { fs::path folder, root; std::uint64_t quota{}; bool writable{}; };
  [[nodiscard]] std::vector<Place> places(const FxBakeAddress& address) {
    std::vector<Place> result;
    const auto name = folder_name(address);
    const auto project = projects.find(address.document.text());
    if (project != projects.end()) result.push_back({project->second / name, project->second, ~0ULL, true});
    for (const auto& folder : earlier[address.document.text()]) result.push_back({folder / name, folder, ~0ULL, false});
    for (const auto& [root, quota] : roots())
      result.push_back({root / address.document.text() / name, root, quota, project == projects.end()});
    return result;
  }

  [[nodiscard]] std::vector<std::pair<fs::path, std::uint64_t>> roots() {
    std::vector<std::pair<fs::path, std::uint64_t>> result;
    if (test_root) { result.emplace_back(path_of(*test_root) / directory_name, ~0ULL); return result; }
    for (const auto& location : PlaybackCache::instance().preferences().locations)
      result.emplace_back(path_of(location.path) / directory_name, location.quota);
    return result;
  }
  // Caller holds the mutex; header reads are small and run once per Baker.
  Index& index(const FxBakeAddress& address) {
    auto& found = indices[address];
    if (found.scanned) return found;
    found.scanned = true;
    for (const auto& place : places(address)) {
      const auto& folder = place.folder;
      std::error_code error;
      if (!fs::is_directory(folder, error)) continue;
      for (const auto& entry : fs::directory_iterator(folder, error)) {
        const auto& file = entry.path();
        if (file.extension() == ".part") { fs::remove(file, error); continue; }  // abandoned write
        if (file.extension() != ".vfb") continue;
        std::ifstream input(file, std::ios::binary);
        const auto header = read_header(input);
        if (!header || found.frames.contains(header->frame)) continue;
        found.frames[header->frame] = {info_of(*header, entry.file_size(error)), file};
      }
    }
    return found;
  }
  std::shared_ptr<const FxBakedFrame> resident_frame(const FxBakeHandle& handle) {
    const auto hit = std::ranges::find(resident, handle, &Resident::handle);
    if (hit == resident.end()) return {};
    resident.splice(resident.begin(), resident, hit);
    return hit->pixels;
  }
  void retain(const FxBakeHandle& handle, std::shared_ptr<const FxBakedFrame> pixels) {
    if (resident_frame(handle)) return;
    resident_bytes += pixels->bytes.size();
    resident.push_front({handle, std::move(pixels)});
    while (resident_bytes > ram_budget && resident.size() > 1) {
      resident_bytes -= resident.back().pixels->bytes.size();
      resident.pop_back();
    }
  }
  // Blocking disk read and decode, outside the mutex.
  static std::shared_ptr<const FxBakedFrame> read(const fs::path& file, const FxBakeHandle& handle) {
    std::ifstream input(file, std::ios::binary);
    const auto header = read_header(input);
    if (!header || header->frame != handle.frame ||
        ContentFingerprint{header->fingerprint_low, header->fingerprint_high} != handle.fingerprint) return {};
    std::vector<std::byte> encoded(header->encoded);
    input.read(reinterpret_cast<char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    if (!input) return {};
    auto result = std::make_shared<FxBakedFrame>();
    result->width = header->width; result->height = header->height; result->row_bytes = header->row_bytes;
    result->bounds = {header->x, header->y, header->w, header->h}; result->scale = header->scale;
    result->bytes.resize(header->raw);
    const auto compact = compact_codec();
    const bool decoded = static_cast<FxBakerFormat>(header->format) == FxBakerFormat::compact
        ? compact.decode && compact.decode(encoded, header->width, header->height, result->bytes)
        : decode_half_planes(encoded, result->bytes);
    if (!decoded || checksum(encoded) != header->checksum) return {};
    return result;
  }
  void run(std::stop_token stop) {
    for (;;) {
      FxBakeHandle handle;
      fs::path file;
      {
        std::unique_lock lock(mutex);
        if (!wake.wait(lock, stop, [&] { return !ahead.empty(); })) return;
        handle = ahead.front(); ahead.pop_front();
        auto& frames = index(handle.address).frames;
        const auto stored = frames.find(handle.frame);
        if (resident_frame(handle) || stored == frames.end() || !loading.insert({handle.address, handle.frame}).second) continue;
        file = stored->second.file;
      }
      auto pixels = read(file, handle);
      std::lock_guard lock(mutex);
      loading.erase({handle.address, handle.frame});
      if (pixels) retain(handle, std::move(pixels));
    }
  }
};

FxBakeStore& FxBakeStore::instance() {
  static FxBakeStore store;
  return store;
}
FxBakeStore::FxBakeStore() : impl_(std::make_unique<Impl>()) {
  impl_->reader = std::jthread([impl = impl_.get()](std::stop_token stop) { impl->run(stop); });
}
FxBakeStore::~FxBakeStore() {
  impl_->migration.request_stop();
  impl_->reader.request_stop();
  impl_->wake.notify_all();
}

std::optional<FxBakeHandle> FxBakeStore::find(const FxBakeAddress& address, std::int64_t frame,
                                              const ContentFingerprint& fingerprint) {
  std::lock_guard lock(impl_->mutex);
  const auto& frames = impl_->index(address).frames;
  const auto stored = frames.find(frame);
  if (stored == frames.end() || stored->second.info.fingerprint != fingerprint) return std::nullopt;
  const auto& info = stored->second.info;
  return FxBakeHandle{address, frame, fingerprint, info.bounds, info.scale};
}

std::shared_ptr<const FxBakedFrame> FxBakeStore::load(const FxBakeHandle& handle) {
  fs::path file;
  {
    std::lock_guard lock(impl_->mutex);
    auto& frames = impl_->index(handle.address).frames;
    // Read the frames playback reaches next (stale ones are skipped by their fingerprint).
    for (auto next = frames.upper_bound(handle.frame); next != frames.end() &&
             next->first <= handle.frame + static_cast<std::int64_t>(read_ahead); ++next)
      impl_->ahead.push_back({handle.address, next->first, next->second.info.fingerprint,
                              next->second.info.bounds, next->second.info.scale});
    while (impl_->ahead.size() > 4 * read_ahead) impl_->ahead.pop_front();
    impl_->wake.notify_one();
    if (auto pixels = impl_->resident_frame(handle)) return pixels;
    const auto stored = frames.find(handle.frame);
    if (stored == frames.end()) return {};
    file = stored->second.file;
  }
  auto pixels = Impl::read(file, handle);
  if (!pixels) return {};
  std::lock_guard lock(impl_->mutex);
  impl_->retain(handle, pixels);
  return pixels;
}

FxBakeWriteResult FxBakeStore::write(const FxBakeAddress& address, std::int64_t frame,
                                     const ContentFingerprint& fingerprint, FxBakerFormat format,
                                     const FxBakedFrame& pixels) {
  if (!pixels.width || !pixels.height || pixels.row_bytes != pixels.width * 8 ||
      pixels.bytes.size() != std::size_t(pixels.row_bytes) * pixels.height) return FxBakeWriteResult::failed;
  const auto compact = compact_codec();
  if (format == FxBakerFormat::compact && !compact.encode) return FxBakeWriteResult::failed;
  const auto encoded = format == FxBakerFormat::compact
      ? compact.encode(pixels.bytes, pixels.width, pixels.height) : encode_half_planes(pixels.bytes);
  if (encoded.empty()) return FxBakeWriteResult::failed;
  FileHeader header;
  header.format = static_cast<std::uint32_t>(format);
  header.width = pixels.width; header.height = pixels.height; header.row_bytes = pixels.row_bytes;
  header.frame = frame; header.fingerprint_low = fingerprint.low; header.fingerprint_high = fingerprint.high;
  header.x = pixels.bounds.x; header.y = pixels.bounds.y; header.w = pixels.bounds.width; header.h = pixels.bounds.height;
  header.scale = pixels.scale;
  header.raw = pixels.bytes.size(); header.encoded = encoded.size(); header.checksum = checksum(encoded);
  const auto size = sizeof header + encoded.size();
  std::vector<Impl::Place> places;
  std::map<fs::path, std::uint64_t> used;
  {
    std::lock_guard lock(impl_->mutex);
    places = impl_->places(address);
    std::erase_if(places, [](const Impl::Place& place) { return !place.writable; });
    for (const auto& [folder, root, quota, writable] : places) {
      if (quota == ~0ULL) continue;  // a project folder: only free space limits it
      auto [usage, fresh] = impl_->root_usage.try_emplace(root, 0);
      if (fresh) {
        std::error_code error;
        for (fs::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error))
          if (it->is_regular_file(error)) usage->second += it->file_size(error);
      }
      used[root] = usage->second;
    }
  }
  if (places.empty()) return FxBakeWriteResult::no_location;
  // Cache locations give bakes their own allowance of each quota: the playback cache
  // fills its share by design, and its disposable frames must not starve explicit bakes.
  for (const auto& [folder, root, quota, writable] : places) {
    const std::uint64_t occupied = used[root];
    std::error_code error;
    fs::create_directories(folder, error);
    if (error) continue;
    const auto space = fs::space(folder, error);
    if (error || (quota != ~0ULL && occupied + size > quota) || space.available < size) continue;
    const auto file = folder / (std::to_string(frame) + ".vfb");
    auto part = file; part += ".part";
    {
      std::ofstream output(part, std::ios::binary | std::ios::trunc);
      output.write(reinterpret_cast<const char*>(&header), sizeof header);
      output.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
      output.flush();
      if (!output) { output.close(); fs::remove(part, error); return FxBakeWriteResult::failed; }
    }
    fs::rename(part, file, error);
    if (error) { fs::remove(part, error); return FxBakeWriteResult::failed; }
    std::lock_guard lock(impl_->mutex);
    auto& index = impl_->index(address);
    if (quota != ~0ULL) {
      if (const auto old = index.frames.find(frame); old != index.frames.end())
        impl_->root_usage[root] -= std::min(impl_->root_usage[root], old->second.info.disk_bytes);
      impl_->root_usage[root] += size;
    }
    index.frames[frame] = {info_of(header, size), file};
    // A rewritten frame's old pixels must not stay resident under the new handle.
    std::erase_if(impl_->resident, [&](const Impl::Resident& entry) {
      const bool stale = entry.handle.address == address && entry.handle.frame == frame;
      if (stale) impl_->resident_bytes -= entry.pixels->bytes.size();
      return stale;
    });
    ++impl_->generation;
    return FxBakeWriteResult::written;
  }
  return FxBakeWriteResult::quota_full;
}

void FxBakeStore::clear(const FxBakeAddress& address) {
  std::lock_guard lock(impl_->mutex);
  // Folders of earlier saves belong to those files: they are left alone.
  for (const auto& place : impl_->places(address)) {
    if (!place.writable && place.quota == ~0ULL) continue;
    std::error_code error;
    fs::remove_all(place.folder, error);
  }
  impl_->indices[address] = Impl::Index{true, {}};
  impl_->root_usage.clear();  // recounted on the next write
  // Resident pixels stay until evicted: scenes evaluated before the clear still draw correctly.
  ++impl_->generation;
}

std::map<std::int64_t, FxBakeFrameInfo> FxBakeStore::frames(const FxBakeAddress& address) {
  std::lock_guard lock(impl_->mutex);
  std::map<std::int64_t, FxBakeFrameInfo> result;
  for (const auto& [frame, stored] : impl_->index(address).frames) result.emplace(frame, stored.info);
  return result;
}

std::optional<std::string> FxBakeStore::folder(const FxBakeAddress& address, bool whole_document) {
  std::lock_guard lock(impl_->mutex);
  const auto places = impl_->places(address);
  if (places.empty()) return std::nullopt;
  // The written folder: the project's once saved, else the cache's.
  auto result = whole_document && places.front().quota == ~0ULL ? places.front().root
      : whole_document ? places.front().folder.parent_path() : places.front().folder;
  const auto text = result.u8string();
  return std::string(text.begin(), text.end());
}

std::vector<std::string> FxBakeStore::document_folders(const Uuid& document) {
  std::lock_guard lock(impl_->mutex);
  std::vector<std::string> result;
  const auto add = [&](const fs::path& folder) {
    const auto text = folder.u8string();
    std::string value(text.begin(), text.end());
    if (std::ranges::find(result, value) == result.end()) result.push_back(std::move(value));
  };
  const auto project = impl_->projects.find(document.text());
  if (project != impl_->projects.end()) add(project->second);
  for (const auto& folder : impl_->earlier[document.text()]) add(folder);
  for (const auto& [root, quota] : impl_->roots()) add(root / document.text());
  return result;
}

std::uint64_t FxBakeStore::disk_usage() {
  std::vector<fs::path> roots;
  {
    std::lock_guard lock(impl_->mutex);
    for (const auto& [root, quota] : impl_->roots()) roots.push_back(root);
    for (const auto& [document, folder] : impl_->projects) roots.push_back(folder);
  }
  std::uint64_t total{};
  for (const auto& root : roots) {
    std::error_code error;
    if (!fs::is_directory(root, error)) continue;
    for (fs::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error))
      if (it->is_regular_file(error)) total += it->file_size(error);
  }
  return total;
}

void FxBakeStore::set_document_path(const Uuid& document, const std::string& file) {
  const auto path = path_of(file);
  auto project = path.parent_path() / (path.stem().native() + fs::path(" Bakes").native());
  std::vector<fs::path> sources;
  {
    std::lock_guard lock(impl_->mutex);
    auto& current = impl_->projects[document.text()];
    if (current == project) return;
    if (!current.empty()) impl_->earlier[document.text()].push_back(current);
    current = project;
    for (const auto& [root, quota] : impl_->roots()) sources.push_back(root / document.text());
    std::erase_if(impl_->indices, [&](const auto& entry) { return entry.first.document == document; });
    impl_->root_usage.clear();
    ++impl_->generation;
  }
  // Frames baked before the first save move in. A rename is instant; across file
  // systems the copy runs in the background and the cache copies stay readable meanwhile.
  std::vector<std::pair<fs::path, fs::path>> copies;
  for (const auto& source : sources) {
    std::error_code error;
    if (!fs::is_directory(source, error)) continue;
    fs::create_directories(project, error);
    for (const auto& baker : fs::directory_iterator(source, error)) {
      const auto target = project / baker.path().filename();
      if (fs::exists(target, error)) continue;
      fs::rename(baker.path(), target, error);
      if (error) copies.emplace_back(baker.path(), target);
    }
    fs::remove(source, error);  // only when emptied
  }
  {
    std::lock_guard lock(impl_->mutex);
    std::erase_if(impl_->indices, [&](const auto& entry) { return entry.first.document == document; });
    ++impl_->generation;
  }
  if (copies.empty()) return;
  if (impl_->migration.joinable()) impl_->migration.join();
  impl_->migration = std::jthread([impl = impl_.get(), document, copies = std::move(copies)](std::stop_token stop) {
    for (const auto& [source, target] : copies) {
      std::error_code error;
      fs::create_directories(target, error);
      bool complete = !error;
      for (const auto& file : fs::directory_iterator(source, error)) {
        if (stop.stop_requested()) return;
        if (file.path().extension() != ".vfb") continue;
        auto part = target / file.path().filename(); part += ".part";
        if (!fs::copy_file(file.path(), part, fs::copy_options::overwrite_existing, error)) {
          complete = false;
          continue;
        }
        fs::rename(part, target / file.path().filename(), error);
        if (error) complete = false;
      }
      if (complete && !error) fs::remove_all(source, error);
    }
    std::lock_guard lock(impl->mutex);
    std::erase_if(impl->indices, [&](const auto& entry) { return entry.first.document == document; });
    ++impl->generation;
  });
}

void FxBakeStore::set_compact_codec(FxBakeCompactCodec value) {
  std::lock_guard lock(codec_mutex);
  codec = value;
}

std::uint64_t FxBakeStore::generation() const noexcept { return impl_->generation.load(); }

void FxBakeStore::set_root_for_testing(std::optional<std::string> root) {
  std::lock_guard lock(impl_->mutex);
  impl_->test_root = std::move(root);
  impl_->indices.clear(); impl_->resident.clear(); impl_->root_usage.clear();
  impl_->projects.clear(); impl_->earlier.clear(); impl_->resident_bytes = 0; impl_->ahead.clear();
  ++impl_->generation;
}
} // namespace vecto::core
