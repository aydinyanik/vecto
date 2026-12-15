// Session cache of Data Source images (docs/features/data-sources.md 6.4).
#include "vecto/core/data_image_cache.hpp"

#include "vecto/core/image_intent.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/references.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

constexpr unsigned kMaximumWorkers = 4;

// What names one revision of a file.
struct Stamp final {
  bool exists{};
  std::uintmax_t size{};
  std::int64_t time{};
  friend bool operator==(const Stamp&, const Stamp&) = default;
};

bool address(std::string_view file) noexcept { return file.find("://") != std::string_view::npos; }

Stamp stamp_of(const std::string& file) {
  Stamp stamp;
  std::error_code error;
  const auto path = reference_file_path(file);
  if (!std::filesystem::is_regular_file(path, error)) return stamp;
  stamp.size = std::filesystem::file_size(path, error);
  if (error) return {};
  stamp.time = static_cast<std::int64_t>(std::filesystem::last_write_time(path, error).time_since_epoch().count());
  if (error) return {};
  stamp.exists = true;
  return stamp;
}

}  // namespace

std::string data_image_key(std::string_view file) {
  std::string key(file);
#ifdef _WIN32
  if (!address(file))
    for (auto& c : key) {
      if (c == '\\') c = '/';
      else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
#endif
  return key;
}

struct DataImageCache::State final {
  struct Entry {
    std::string file;
    std::shared_ptr<const DataImage> image;  // Null until the first load publishes.
    Stamp stamp;
    std::uint64_t generation{};  // A dropped and requested again entry ignores its old load.
    bool loading{};
  };

  mutable std::mutex mutex;
  mutable std::condition_variable_any changed;  // Work arrived, or a load finished.
  std::unordered_map<std::string, Entry> entries;
  std::deque<std::string> queue;
  std::shared_ptr<const DataImageDecoder> decoder;
  std::shared_ptr<const std::function<void()>> notify;
  std::shared_ptr<const DataImageMap> published = std::make_shared<const DataImageMap>();
  std::atomic<std::uint64_t> revision{};
  std::uint64_t generation{};
  std::uint64_t decodes{};
  std::size_t loading{};
  bool check{}, checking{};
  std::vector<std::jthread> workers;  // Last: joined before the state they use goes away.

  // All below run with the mutex held.
  void enqueue(const std::string& key, Entry& entry) {
    if (entry.loading) return;
    entry.loading = true;
    entry.generation = ++generation;
    ++loading;
    queue.push_back(key);
    start_workers();
    changed.notify_all();
  }

  void start_workers() {
    if (!workers.empty()) return;
    const auto count = std::clamp(std::thread::hardware_concurrency() / 4, 1U, kMaximumWorkers);
    for (unsigned i = 0; i < count; ++i) workers.emplace_back([this](std::stop_token stop) { run(stop); });
  }

  void publish() {
    auto map = std::make_shared<DataImageMap>();
    map->reserve(entries.size());
    for (const auto& [key, entry] : entries)
      if (entry.image) map->emplace(key, entry.image);
    published = std::move(map);
    ++revision;
  }

  void erase(std::unordered_map<std::string, Entry>::iterator& entry) {
    if (entry->second.loading) {
      --loading;
      std::erase(queue, entry->first);
    }
    entry = entries.erase(entry);
  }

  std::size_t bytes() const {
    std::size_t total{};
    for (const auto& [key, entry] : entries)
      if (entry.image && entry.image->pixels) total += image_pixel_bytes(*entry.image->pixels);
    return total;
  }

  // Makes room for `size` more bytes: the least recently read images that nothing draws go first.
  bool admit(std::size_t size) {
    const auto budget = image_limits::decoded_budget();
    auto total = bytes() + size;
    while (total > budget) {
      auto oldest = entries.end();
      for (auto it = entries.begin(); it != entries.end(); ++it) {
        const auto& image = it->second.image;
        if (it->second.loading || !image || !image->pixels || image->pixels.use_count() > 1) continue;
        if (oldest == entries.end() || image->last_used < oldest->second.image->last_used) oldest = it;
      }
      if (oldest == entries.end()) return false;
      total -= image_pixel_bytes(*oldest->second.image->pixels);
      erase(oldest);
    }
    return true;
  }

  // A worker: one file at a time, or one comparison of every known file with the disk.
  void run(std::stop_token stop) {
    std::unique_lock lock(mutex);
    while (!stop.stop_requested()) {
      if (!changed.wait(lock, stop, [&] { return !queue.empty() || (check && !checking); })) return;
      if (!queue.empty()) load(lock, stop);
      else compare(lock);
    }
  }

  void load(std::unique_lock<std::mutex>& lock, std::stop_token stop) {
    const auto key = queue.front();
    queue.pop_front();
    const auto found = entries.find(key);
    if (found == entries.end()) return;
    const auto file = found->second.file;
    const auto expected = found->second.generation;
    const auto decode = decoder;
    lock.unlock();
    Stamp stamp;
    DataImageLoad result;
    if (address(file)) {
      result = decoded(decode, file, stop);
    } else if (!reference_file_path(file).is_absolute()) {
      result.missing = true;
      result.message = "Set the Data Source's Files Folder to find \"" + file + "\"";
    } else if (stamp = stamp_of(file); !stamp.exists) {
      result.missing = true;
      result.message = "The image file is missing: " + file;
    } else {
      result = decoded(decode, file, stop);
    }
    auto image = std::make_shared<DataImage>();
    image->file = file;
    lock.lock();
    if (result.pixels) ++decodes;
    const auto current = entries.find(key);
    if (current == entries.end() || current->second.generation != expected || stop.stop_requested()) return;
    if (result.pixels && !admit(image_pixel_bytes(*result.pixels))) {
      result.pixels.reset();
      result.message = "The images of this document need more than " +
          image_limits::budget_text(image_limits::decoded_budget()) + " of memory";
    }
    auto& entry = entries.find(key)->second;
    image->status = result.pixels ? DataImageStatus::ready
                    : result.missing ? DataImageStatus::missing
                                     : DataImageStatus::failed;
    image->message = std::move(result.message);
    image->pixels = std::move(result.pixels);
    entry.image = std::move(image);
    entry.stamp = stamp;
    entry.loading = false;
    --loading;
    publish();
    const auto posted = notify;
    changed.notify_all();
    lock.unlock();
    if (posted && *posted) (*posted)();
    lock.lock();
  }

  static DataImageLoad decoded(const std::shared_ptr<const DataImageDecoder>& decode, const std::string& file,
                               std::stop_token stop) {
    if (!decode || !*decode) return {{}, false, "Images cannot be loaded here"};
    try {
      auto result = (*decode)(file, stop);
      if (!result.pixels && result.message.empty()) result.message = "The image could not be read: " + file;
      return result;
    } catch (const std::exception& error) {
      return {{}, false, "The image could not be read: " + file + " (" + error.what() + ")"};
    }
  }

  void compare(std::unique_lock<std::mutex>& lock) {
    check = false;
    checking = true;
    std::vector<std::pair<std::string, std::string>> files;
    for (const auto& [key, entry] : entries)
      if (!entry.loading && !address(entry.file) && reference_file_path(entry.file).is_absolute())
        files.emplace_back(key, entry.file);
    lock.unlock();
    std::vector<Stamp> stamps;
    stamps.reserve(files.size());
    for (const auto& [key, file] : files) stamps.push_back(stamp_of(file));
    lock.lock();
    checking = false;
    for (std::size_t i = 0; i < files.size(); ++i)
      if (const auto found = entries.find(files[i].first);
          found != entries.end() && found->second.image && found->second.stamp != stamps[i])
        enqueue(found->first, found->second);
  }
};

DataImageCache::DataImageCache() : state_(std::make_unique<State>()) {}

DataImageCache::~DataImageCache() {
  {
    const std::scoped_lock lock(state_->mutex);
    for (auto& worker : state_->workers) worker.request_stop();
  }
  state_->workers.clear();
}

void DataImageCache::set_decoder(DataImageDecoder decoder, std::function<void()> changed) {
  const std::scoped_lock lock(state_->mutex);
  state_->decoder = decoder ? std::make_shared<const DataImageDecoder>(std::move(decoder)) : nullptr;
  state_->notify = changed ? std::make_shared<const std::function<void()>>(std::move(changed)) : nullptr;
}

bool DataImageCache::has_decoder() const {
  const std::scoped_lock lock(state_->mutex);
  return static_cast<bool>(state_->decoder);
}

bool DataImageCache::request(const std::string& file) {
  if (file.empty()) return false;
  const std::scoped_lock lock(state_->mutex);
  if (!state_->decoder) return false;
  const auto key = data_image_key(file);
  auto& entry = state_->entries[key];
  if (entry.image || entry.loading) return true;
  entry.file = file;
  state_->enqueue(key, entry);
  return true;
}

void DataImageCache::retain(const std::unordered_set<std::string>& keys) {
  const std::scoped_lock lock(state_->mutex);
  bool dropped{};
  for (auto it = state_->entries.begin(); it != state_->entries.end();) {
    if (keys.contains(it->first)) {
      ++it;
      continue;
    }
    state_->erase(it);
    dropped = true;
  }
  if (!dropped) return;
  state_->publish();
  state_->changed.notify_all();
}

void DataImageCache::recheck(bool retry) {
  const std::scoped_lock lock(state_->mutex);
  if (state_->entries.empty() || !state_->decoder) return;
  if (retry)
    for (auto& [key, entry] : state_->entries)
      if (entry.image && !entry.image->pixels) state_->enqueue(key, entry);
  state_->check = true;
  state_->start_workers();
  state_->changed.notify_all();
}

void DataImageCache::clear() { retain({}); }

std::shared_ptr<const DataImageMap> DataImageCache::images() const {
  const std::scoped_lock lock(state_->mutex);
  return state_->published;
}

std::uint64_t DataImageCache::revision() const noexcept { return state_->revision; }

bool DataImageCache::empty() const {
  const std::scoped_lock lock(state_->mutex);
  return state_->entries.empty();
}

DataImageStatistics DataImageCache::statistics() const {
  const std::scoped_lock lock(state_->mutex);
  return {state_->decodes, state_->entries.size(), state_->loading, state_->bytes()};
}

bool DataImageCache::wait(std::stop_token stop, std::chrono::steady_clock::time_point deadline) const {
  std::unique_lock lock(state_->mutex);
  return state_->changed.wait_until(lock, stop, deadline, [&] { return state_->loading == 0; });
}

}  // namespace vecto::core
