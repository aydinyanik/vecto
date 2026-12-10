#include "scan_still_source.hpp"

#include "vecto/core/half_float.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/image_io/image_io.hpp"

#include <QtCore/QCryptographicHash>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <list>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr unsigned kPreviewEdge = 256;  // long edge of the low-resolution copy each source holds
constexpr unsigned kWorkers = 2;

struct FileStamp final {
  std::filesystem::file_time_type time;
  std::uintmax_t size{};
  friend bool operator==(const FileStamp&, const FileStamp&) = default;
};

std::filesystem::path path_of(const core::ImageIntent& intent) {
  return std::filesystem::path(std::u8string(intent.locator.begin(), intent.locator.end()));
}

FileStamp stamp_of(const std::filesystem::path& path) {
  std::error_code error;
  FileStamp stamp{std::filesystem::last_write_time(path, error), 0};
  if (!error) stamp.size = std::filesystem::file_size(path, error);
  if (error) throw std::runtime_error("Missing scan: " + path.string() + "; use Relink Image to repair");
  return stamp;
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& path, std::uintmax_t size, std::stop_token stop) {
  if (size == 0 || size > core::image_limits::source_bytes) throw std::runtime_error("Scan is empty or exceeds the image size limit");
  std::ifstream file(path, std::ios::binary);
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  for (std::size_t offset = 0; offset < bytes.size();) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    const auto count = std::min<std::size_t>(4 << 20, bytes.size() - offset);
    if (!file.read(reinterpret_cast<char*>(bytes.data() + offset), static_cast<std::streamsize>(count)))
      throw std::runtime_error("Unreadable scan: " + path.string());
    offset += count;
  }
  return bytes;
}

image_io::InputSpace input_space(core::ImageInputSpace space) {
  return space == core::ImageInputSpace::srgb ? image_io::InputSpace::assign_srgb
       : space == core::ImageInputSpace::linear_srgb ? image_io::InputSpace::assign_linear_srgb
                                                     : image_io::InputSpace::automatic;
}

std::shared_ptr<const core::ImagePixels> decode_scan(std::span<const std::uint8_t> bytes, const core::ImageIntent& intent,
                                                     std::stop_token stop) {
  auto decoded = image_io::decode(bytes, input_space(intent.input_space), {}, stop, intent.locator, image_io::PixelStorage::half,
                                  0, static_cast<image_io::InputAlpha>(intent.alpha));
  if (decoded.half_pixels.empty()) throw std::runtime_error("Scan needs an explicit input color space: " + intent.locator);
  auto pixels = std::make_shared<core::ImagePixels>();
  const auto& meta = decoded.metadata;
  pixels->width = meta.width; pixels->height = meta.height;
  pixels->source_width = meta.source_width; pixels->source_height = meta.source_height;
  pixels->orientation = meta.orientation;
  pixels->data_x = meta.data_x; pixels->data_y = meta.data_y;
  pixels->full_x = meta.full_x; pixels->full_y = meta.full_y;
  pixels->full_width = meta.full_width; pixels->full_height = meta.full_height;
  pixels->status = meta.warning;
  pixels->half_rgba = std::move(decoded.half_pixels);
  pixels->interpretation = "Stream from Disk";
  return pixels;
}

// Box-filtered copy with a long edge of at most kPreviewEdge, drawn while the full
// scan is not resident.
std::shared_ptr<const core::ImagePixels> preview_of(const core::ImagePixels& full) {
  const auto edge = std::max(full.width, full.height);
  if (!edge) return {};
  const auto factor = std::max(1u, (edge + kPreviewEdge - 1) / kPreviewEdge);
  auto preview = std::make_shared<core::ImagePixels>();
  preview->width = std::max(1u, full.width / factor); preview->height = std::max(1u, full.height / factor);
  preview->source_width = preview->width; preview->source_height = preview->height;
  preview->full_width = int(preview->width); preview->full_height = int(preview->height);
  preview->interpretation = full.interpretation;
  preview->half_rgba.resize(std::size_t(preview->width) * preview->height);
  for (std::uint32_t y = 0; y < preview->height; ++y)
    for (std::uint32_t x = 0; x < preview->width; ++x) {
      float sum[4]{};
      for (std::uint32_t j = 0; j < factor; ++j)
        for (std::uint32_t i = 0; i < factor; ++i) {
          const auto& source = full.half_rgba[std::size_t(y * factor + j) * full.width + (x * factor + i)];
          for (int c = 0; c < 4; ++c) sum[c] += core::half_to_float(source[c]);
        }
      auto& target = preview->half_rgba[std::size_t(y) * preview->width + x];
      for (int c = 0; c < 4; ++c) target[c] = core::float_to_half(sum[c] / float(factor * factor));
    }
  return preview;
}

class ScanStillSource;

// Process-wide decoded scans and the decode queue they share.
class ScanCache final {
 public:
  static ScanCache& instance() {
    static ScanCache cache;
    return cache;
  }
  std::shared_ptr<const core::ImagePixels> find(const std::string& key) {
    std::lock_guard lock(mutex_);
    const auto found = entries_.find(key);
    if (found == entries_.end()) return {};
    recency_.splice(recency_.begin(), recency_, found->second.position);
    return found->second.pixels;
  }
  void insert(const std::string& key, std::shared_ptr<const core::ImagePixels> pixels) {
    const auto bytes = core::image_pixel_bytes(*pixels);
    if (bytes > kScanCacheBytes) return;
    std::lock_guard lock(mutex_);
    if (const auto found = entries_.find(key); found != entries_.end()) erase(found);
    while (bytes_ + bytes > kScanCacheBytes && !recency_.empty()) erase(entries_.find(recency_.back()));
    recency_.push_front(key);
    entries_.emplace(key, Entry{std::move(pixels), bytes, recency_.begin()});
    bytes_ += bytes;
  }
  // Interactive requests go first (newest first); `background` ones (preview warm-up after open) last.
  void request(const std::string& key, std::weak_ptr<ScanStillSource> source, bool background) {
    {
      std::lock_guard lock(mutex_);
      if (busy_.contains(key)) return;
      const auto queued = std::ranges::find(queue_, key, &Request::key);
      if (queued != queue_.end()) {
        if (background) return;
        auto moved = std::move(*queued);
        moved.background = false;
        queue_.erase(queued);
        queue_.push_front(std::move(moved));
      } else if (background) {
        queue_.push_back({key, std::move(source), true});
      } else {
        queue_.push_front({key, std::move(source), false});
      }
    }
    wake_.notify_one();
  }
  std::size_t bytes() {
    std::lock_guard lock(mutex_);
    return bytes_;
  }

 private:
  struct Entry final {
    std::shared_ptr<const core::ImagePixels> pixels;
    std::size_t bytes{};
    std::list<std::string>::iterator position;
  };
  struct Request final {
    std::string key;
    std::weak_ptr<ScanStillSource> source;
    bool background{};  // preview warm-up only: the full decode is not kept
  };
  ScanCache() {
    for (unsigned i = 0; i < kWorkers; ++i) workers_.emplace_back([this](std::stop_token stop) { run(stop); });
  }
  ~ScanCache() {
    for (auto& worker : workers_) worker.request_stop();
    wake_.notify_all();
  }
  void erase(std::unordered_map<std::string, Entry>::iterator found) {
    bytes_ -= found->second.bytes;
    recency_.erase(found->second.position);
    entries_.erase(found);
  }
  void run(std::stop_token stop);

  std::mutex mutex_;
  std::condition_variable_any wake_;
  std::unordered_map<std::string, Entry> entries_;
  std::list<std::string> recency_;
  std::size_t bytes_{};
  std::deque<Request> queue_;
  std::unordered_map<std::string, bool> busy_;
  std::vector<std::jthread> workers_;
};

class ScanStillSource final : public core::VideoFrameSource, public std::enable_shared_from_this<ScanStillSource> {
 public:
  ScanStillSource(core::ImageIntent intent, FileStamp stamp)
      : intent_(std::move(intent)), stamp_(stamp),
        key_(intent_.locator + "|" + std::to_string(stamp.time.time_since_epoch().count()) + "|" +
             std::to_string(stamp.size) + "|" + core::image_decode_settings(intent_)) {}
  std::shared_ptr<const core::ImagePixels> frame(double, bool wait, bool* exact = nullptr) override {
    if (exact) *exact = true;
    if (auto pixels = ScanCache::instance().find(key_)) return pixels;
    if (!wait) {
      if (exact) *exact = false;
      ScanCache::instance().request(key_, weak_from_this(), false);
      std::lock_guard lock(mutex_);
      return preview_;
    }
    try {
      auto pixels = decode({});
      ScanCache::instance().insert(key_, pixels);
      return pixels;
    } catch (const std::exception& error) {
      fail(error.what());
      if (exact) *exact = false;
      return {};
    }
  }
  std::uint64_t revision() const noexcept override { return revision_.load(); }
  std::string error() const override {
    std::lock_guard lock(mutex_);
    return error_;
  }
  const std::string& key() const noexcept { return key_; }
  // Worker thread: decodes, keeps the preview and announces the new pixels.
  std::shared_ptr<const core::ImagePixels> decode(std::stop_token stop) {
    if (stamp_of(path_of(intent_)) != stamp_) throw std::runtime_error("Scan changed on disk; use Update Image: " + intent_.locator);
    const auto bytes = read_file(path_of(intent_), stamp_.size, stop);
    auto pixels = decode_scan(bytes, intent_, stop);
    std::lock_guard lock(mutex_);
    if (!preview_) preview_ = preview_of(*pixels);
    return pixels;
  }
  void seed(const std::shared_ptr<const core::ImagePixels>& pixels) {
    std::lock_guard lock(mutex_);
    preview_ = preview_of(*pixels);
  }
  void fail(std::string message) {
    {
      std::lock_guard lock(mutex_);
      error_ = std::move(message);
    }
    ++revision_;
  }
  void ready() { ++revision_; }

 private:
  core::ImageIntent intent_;
  FileStamp stamp_;
  std::string key_;
  mutable std::mutex mutex_;
  std::shared_ptr<const core::ImagePixels> preview_;
  std::string error_;
  std::atomic<std::uint64_t> revision_{1};
};

void ScanCache::run(std::stop_token stop) {
  while (!stop.stop_requested()) {
    Request request;
    {
      std::unique_lock lock(mutex_);
      if (!wake_.wait(lock, stop, [&] { return !queue_.empty(); })) return;
      request = std::move(queue_.front());
      queue_.pop_front();
      if (entries_.contains(request.key)) continue;
      busy_[request.key] = true;
    }
    if (const auto source = request.source.lock()) {
      try {
        auto pixels = source->decode(stop);
        if (!request.background) {
          insert(request.key, std::move(pixels));
          source->ready();
        }
      } catch (const std::exception& error) {
        if (!stop.stop_requested()) source->fail(error.what());
      }
    }
    std::lock_guard lock(mutex_);
    busy_.erase(request.key);
  }
}

}  // namespace

std::shared_ptr<core::VideoFrameSource> open_scan_still(const core::ImageIntent& intent) {
  auto source = std::make_shared<ScanStillSource>(intent, stamp_of(path_of(intent)));
  // Warm the preview in the background so flipping shows every scan at once.
  ScanCache::instance().request(source->key(), source, true);
  return source;
}

core::ImageIntent prepare_scan_still(const std::filesystem::path& path, std::stop_token stop) {
  core::ImageIntent intent;
  const auto text = path.u8string();
  intent.locator.assign(text.begin(), text.end());
  intent.relative_path = true;
  intent.streamed = true;
  intent.name = "Scan";
  const auto stamp = stamp_of(path);
  const auto bytes = read_file(path, stamp.size, stop);
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(QByteArrayView(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())));
  intent.digest = hash.result().toHex().toStdString();
  intent.asset = core::make_uuid_v7();
  const auto pixels = decode_scan(bytes, intent, stop);
  intent.interpretation = pixels->interpretation;
  intent.width = pixels->width;
  intent.height = pixels->height;
  auto source = std::make_shared<ScanStillSource>(intent, stamp);
  source->seed(pixels);
  ScanCache::instance().insert(source->key(), pixels);
  intent.video_source = std::move(source);
  return intent;
}

std::size_t scan_cache_bytes() noexcept { return ScanCache::instance().bytes(); }

}  // namespace vecto::ui::windows
