#pragma once
// PASS-002: the frames of one image sequence, shared by every image that shows it.
#include "vecto/core/image_intent.hpp"
#include "vecto/image_io/exr_passes.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace vecto::application {

// One pass of a frame as one image shows it. An empty pass is the file's flat image.
struct SequencePass final {
  std::string pass;
  core::ImageAlpha alpha{core::ImageAlpha::automatic};
  friend auto operator<=>(const SequencePass&, const SequencePass&) = default;
};

// Every pass an image asks for joins the store's live set, and each file is read once: the live
// passes of a frame decode together and appear together, so the passes of a Render Passes group
// never show different frames. Passes no image asks for stop being decoded after a few frames.
//
// Decoded frames stay resident while the machine has room (core::automatic_source_memory_limit and
// core::MemoryWatcher), so scrubbing back over them is immediate. Interactive requests never block: they
// return the frame on screen and a worker decodes the newest request. Exact requests (export, playback cache lanes) decode on
// the caller's thread; two lanes asking for one frame share its decode.
class ImageSequenceStore final {
 public:
  struct Spec final {
    std::filesystem::path directory;
    core::ImageSequenceIntent sequence;
    std::size_t slots{};                 // Frames of the range, in frame_step increments.
    core::ImageInputSpace space{};
    friend bool operator==(const Spec&, const Spec&) = default;
  };
  using Pixels = std::shared_ptr<const core::ImagePixels>;

  // The store of `spec`, shared while any image uses it.
  [[nodiscard]] static std::shared_ptr<ImageSequenceStore> acquire(Spec spec);
  // Every store's frames on no screen leave until `bytes` are back; returns what came back.
  static std::uint64_t release_memory(std::uint64_t bytes);
  ~ImageSequenceStore();
  ImageSequenceStore(const ImageSequenceStore&) = delete;
  ImageSequenceStore& operator=(const ImageSequenceStore&) = delete;

  // Reads the folder and returns the sequence's digest. Only new or changed files are read
  // again. Throws without any frame, and in Stop with Error mode when one is missing.
  [[nodiscard]] std::string rescan(std::stop_token stop);
  // Reads the folder unless a scan already did.
  void ensure_scanned(std::stop_token stop);
  // The frame `slot` shows now under the missing-frame mode; none when it shows nothing.
  [[nodiscard]] std::optional<std::size_t> shown_slot(std::size_t slot) const;

  [[nodiscard]] Pixels wait_frame(std::size_t slot, const SequencePass& pass, std::stop_token stop);
  [[nodiscard]] Pixels held_frame(std::size_t slot, const SequencePass& pass, bool* exact);

  [[nodiscard]] const Spec& spec() const noexcept { return spec_; }
  [[nodiscard]] std::filesystem::path frame_path(std::size_t slot) const;
  [[nodiscard]] std::optional<std::filesystem::path> first_present_path() const;
  // Display-window size from the headers of the first frame (EXR), else its decoded size.
  [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> frame_size(std::stop_token stop);
  // The passes the first available frame stores; empty for other formats.
  [[nodiscard]] std::vector<image_io::ExrPass> passes();
  [[nodiscard]] std::optional<core::SourceImageDomain> domain() const;
  [[nodiscard]] core::ImageSequenceReport report() const;
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_.load(); }
  [[nodiscard]] std::uint64_t content_revision() const noexcept { return content_revision_.load(); }
  [[nodiscard]] std::string error() const;

 private:
  explicit ImageSequenceStore(Spec spec);

  struct FrameFile final {
    std::filesystem::path path;
    std::string name;
    std::filesystem::file_time_type modified{};
    std::uintmax_t size{};
    bool present{};
    bool scanned{};
    std::string fingerprint;
    // A file that exists but cannot be decoded (still being written) counts as missing until
    // its size or time differs from this stamp.
    std::optional<std::pair<std::filesystem::file_time_type, std::uintmax_t>> rejected;
    // The arrival the watcher saw last; a frame is taken once it stops changing.
    std::optional<std::pair<std::filesystem::file_time_type, std::uintmax_t>> arriving;
    // NaN/Inf pixels of this file's last decode (the most of its passes); none until decoded.
    std::optional<std::uint64_t> defects;
  };
  struct Frame final {
    std::size_t file{};
    std::map<SequencePass, Pixels> passes;
  };

  [[nodiscard]] std::string frame_name(std::size_t slot) const;
  [[nodiscard]] std::optional<std::size_t> resolve_locked(std::size_t slot) const;
  [[nodiscard]] std::shared_ptr<Frame> resident_locked(std::size_t file);
  [[nodiscard]] std::vector<SequencePass> wanted_locked(std::size_t file);
  void touch_locked(const SequencePass& pass);
  void publish_locked(std::size_t file, std::vector<std::pair<SequencePass, Pixels>> decoded);
  void reject_locked(std::size_t file);
  void evict_to(std::uint64_t limit, std::size_t incoming_bytes);
  [[nodiscard]] std::vector<std::pair<SequencePass, Pixels>> decode_passes(
      std::size_t file, const std::vector<SequencePass>& passes, bool exact, std::stop_token stop);
  void admit(std::size_t bytes, bool exact);
  void watch();
  void run(std::stop_token stop);

  const Spec spec_;
  const bool exr_;
  mutable std::mutex mutex_;
  std::condition_variable decoded_;
  std::condition_variable_any wake_;
  std::vector<FrameFile> files_;
  std::list<std::shared_ptr<Frame>> resident_;  // Most recently used first.
  std::shared_ptr<Frame> displayed_;
  std::map<SequencePass, std::uint64_t> live_;  // Last decode round that asked for each pass.
  std::uint64_t round_{};
  std::uint64_t live_version_{};
  std::map<std::size_t, std::set<SequencePass>> in_flight_;
  std::optional<std::size_t> requested_;
  std::optional<std::pair<std::size_t, std::uint64_t>> attempted_;  // File and live set last tried.
  std::size_t frame_bytes_{};                                       // Of the last decoded frame.
  std::size_t beyond_{};
  std::string error_;
  std::optional<core::SourceImageDomain> domain_;
  std::optional<std::pair<std::uint32_t, std::uint32_t>> size_;
  std::optional<std::vector<image_io::ExrPass>> passes_;  // Headers of the first available frame.
  std::atomic<std::uint64_t> revision_{1};
  std::atomic<std::uint64_t> content_revision_{};
  std::jthread worker_;
};

}  // namespace vecto::application
