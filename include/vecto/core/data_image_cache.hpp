#pragma once
// Session cache of the images that Data Source cells name (docs/features/data-sources.md 6.4).
// Entries are keyed by resolved file and decoded on workers: an evaluation that meets an unknown
// file requests it, draws the missing-image placeholder, and evaluates again once the decode
// published. A path is decoded once per file revision (its modification time and size) and the
// pixels are shared by every reader; an https address is decoded once. Framework-free: the
// desktop installs the decoder, which also downloads addresses.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {

struct ImagePixels;

enum class DataImageStatus : std::uint8_t { ready, missing, failed };

// One file's published state. Immutable and shared by snapshots; a new revision is a new object.
struct DataImage final {
  std::string file;
  DataImageStatus status{DataImageStatus::ready};
  std::string message;  // Why it is missing or failed.
  std::shared_ptr<const ImagePixels> pixels;
  mutable std::atomic<std::uint64_t> last_used{};  // Eviction order only.
};
using DataImageMap = std::unordered_map<std::string, std::shared_ptr<const DataImage>>;

struct DataImageLoad final {
  std::shared_ptr<const ImagePixels> pixels;
  bool missing{};  // The file or address does not exist.
  std::string message;
};
// Reads and decodes one file (an absolute UTF-8 path or an https address). Runs on cache workers.
using DataImageDecoder = std::function<DataImageLoad(const std::string& file, std::stop_token)>;

// The cache key of a resolved file: paths compare without case or separator style on Windows.
[[nodiscard]] std::string data_image_key(std::string_view file);

struct DataImageStatistics final {
  std::uint64_t decodes{};  // Decoder calls that returned pixels, for the whole session.
  std::size_t files{};
  std::size_t loading{};
  std::size_t bytes{};
};

class DataImageCache final {
 public:
  DataImageCache();
  DataImageCache(const DataImageCache&) = delete;
  DataImageCache& operator=(const DataImageCache&) = delete;
  ~DataImageCache();

  // Without a decoder nothing loads and requests are refused. `changed` runs on a worker after
  // each publication; it must only post to the caller's thread.
  void set_decoder(DataImageDecoder decoder, std::function<void()> changed);
  [[nodiscard]] bool has_decoder() const;
  // Starts loading an unknown file. Thread-safe and non-blocking; false without a decoder.
  bool request(const std::string& file);
  // Drops every entry whose key is not in `keys` (6.4: an entry lives while a reader uses it).
  void retain(const std::unordered_set<std::string>& keys);
  // Compares known files with the disk on a worker and reloads changed ones, keeping their old
  // pixels until the new ones are ready. `retry` also loads failed and missing addresses again.
  void recheck(bool retry);
  void clear();

  // The published images; a new map object after every change.
  [[nodiscard]] std::shared_ptr<const DataImageMap> images() const;
  [[nodiscard]] std::uint64_t revision() const noexcept;
  [[nodiscard]] bool empty() const;
  [[nodiscard]] DataImageStatistics statistics() const;
  // Blocks until nothing loads, for output workers only. False on stop or at the deadline.
  [[nodiscard]] bool wait(std::stop_token, std::chrono::steady_clock::time_point deadline) const;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto::core
