#pragma once
#include "media_source_resources.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/render_pass_placement.hpp"
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <algorithm>
#include <utility>
#include <vector>

namespace vecto::core { class Document; }
namespace vecto::ui::windows {
struct PreparedImage {
  core::ImageIntent intent;
  std::shared_ptr<const core::ImagePixels> pixels;
};
// One render pass (AOV) of a multichannel EXR source, as the Pass control lists it.
struct ImagePassInfo {
  std::string name, channels;  // channels: "RGBA", "Z" or "X,Y" (suffixes, comma-joined when longer).
  std::string kind;            // application::render_pass_kind_name: beauty, light, color_filter, utility.
};
// Render passes of an EXR source; empty for other formats and malformed files.
[[nodiscard]] std::vector<ImagePassInfo> image_passes(const core::ImageIntent&);  // From its retained source.
// The passes of `image`'s EXR file, read from the retained source of any image of that file.
[[nodiscard]] std::vector<ImagePassInfo> document_image_passes(const core::Document&, const core::ImageIntent& image);
// Single Frame: the still of the frame an image sequence shows at the timeline time; its source must
// be read again. Throws without a frame there, or in a build without video media.
[[nodiscard]] core::ImageIntent image_sequence_still_at(const core::Document&, core::ImageIntent image, double timeline_seconds);
// The pass Beauty Pass Only keeps: the beauty `passes` holds, else its first pass.
[[nodiscard]] std::string beauty_pass_name(const std::vector<ImagePassInfo>& passes);
struct ImageJobResult {
  std::vector<PreparedImage> images;
  // Place (PASS-001): multichannel EXRs with light passes, each planned as a Render Passes
  // group; `pass_images` holds their decoded passes, published by content key.
  std::vector<core::RenderPassPlacement> render_passes;
  std::vector<PreparedImage> pass_images;
  // Requests named `undecoded`: their source is read and identified, their pixels wait until shown.
  std::vector<core::ImageIntent> undecoded;
  std::string error;
  bool cancelled{};
  std::shared_ptr<MediaSourceResources> owned_sources;
};
// A source a job makes on its worker before preparing, with pixels when making it yielded them.
struct GeneratedImageSource {
  core::ImageIntent intent;
  std::shared_ptr<const core::ImagePixels> pixels;
};
// One bounded sequential worker. Publication belongs to its caller, which checks
// the captured document/selection revision before committing the complete batch.
class ImageLinkJob final {
 public:
  using Cache = std::unordered_map<std::string, std::shared_ptr<const core::ImagePixels>>;
  using SourceStep = std::function<GeneratedImageSource(std::stop_token)>;
  // `detect_render_passes` (Place): an EXR with light passes becomes a Render Passes plan,
  // read once with its light, filter and alpha passes decoded together; utility passes stay
  // undecoded. Other files, and EXRs with nothing to rebuild, prepare as single images.
  // `generate` adds one source made on the worker, for work too slow for the calling thread.
  // With detection on, an EXR among numbered frames becomes one clip of them (PASS-002) running at
  // `sequence_rate`, the document's frame rate.
  void start(std::vector<core::ImageIntent> requests, bool accept_changes, Cache cache = {},
             bool detect_render_passes = false, MediaResourceRequest resources = {}, SourceStep generate = {},
             double sequence_rate = 24, std::vector<core::Uuid> undecoded = {});
  // Pixels of straight 8-bit RGBA rows, as decoding their untagged PNG yields (image_io).
  [[nodiscard]] static std::shared_ptr<const core::ImagePixels> convert_srgb8(
      std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height, std::size_t stride, bool alpha,
      std::stop_token stop);
  // Pixels of one still file, or of its bytes, as a placed image shows them. Worker only;
  // throws on unreadable or oversized images and on cancellation.
  [[nodiscard]] static std::shared_ptr<const core::ImagePixels> decode_still(const std::filesystem::path& path,
                                                                             std::stop_token stop);
  [[nodiscard]] static std::shared_ptr<const core::ImagePixels> decode_still(std::span<const std::uint8_t> bytes,
                                                                             const std::string& name, std::stop_token stop);
  void start_audio(core::ImageIntent);
  void cancel() { worker_.request_stop(); }
  std::optional<ImageJobResult> take();
  // Within one batch, every layer image of a source file shares one read and one digest.
  // Render passes requested by the batch (by pass_group()) decode together on first need.
  struct SourceMemo {
    std::unordered_map<std::string, std::shared_ptr<const core::ImageOriginal>> files;
    std::vector<std::pair<std::shared_ptr<const core::ImageOriginal>, std::string>> digests;
    std::unordered_map<std::string, std::vector<std::pair<std::string, core::ImageAlpha>>> passes;
    std::unordered_map<std::string, std::shared_ptr<const core::ImagePixels>> decoded_passes;  // By content key.
    void request_pass(const core::ImageIntent& image) {
      auto& requested = passes[pass_group(image)];
      const std::pair request{image.pass, image.alpha};
      if (std::ranges::find(requested, request) == requested.end()) requested.push_back(request);
    }
  };
  // Passes of one file that decode in one call: same source and input space (each
  // pass keeps its own alpha interpretation).
  [[nodiscard]] static std::string pass_group(const core::ImageIntent& image) {
    return image.locator + "\n" + std::to_string(static_cast<int>(image.input_space));
  }
  static PreparedImage prepare(core::ImageIntent, bool accept_changes, std::stop_token, const Cache& = {},
                               SourceMemo* = nullptr, bool defer_video_audio = false);
  // Reads (or reuses from `memo`) the still source at `path` and sets the intent's
  // original, digest and asset; throws on a missing, oversized or changed file. Without
  // `hash`, only reads the bytes into `memo` (the caller digests them).
  static void read_source(core::ImageIntent&, const std::filesystem::path& path, bool accept_changes,
                          std::stop_token, SourceMemo* = nullptr, bool hash = true);
 private:
  [[nodiscard]] static bool render_pass_candidate(const core::ImageIntent&);
  // Plans and decodes `request` as a Render Passes group into `result`; false (with the file
  // read and hashed into `memo`) when it is not an EXR with light passes.
  static bool prepare_render_passes(const core::ImageIntent& request, std::stop_token, const Cache&, SourceMemo&,
                                    ImageJobResult&, std::size_t& total);
  // Plans a clip of numbered frames as a Render Passes group; false when it stays one image, which
  // then shows `clip.pass` when its frames store several passes.
  static bool prepare_sequence_passes(core::ImageIntent& clip, bool custom_name, std::stop_token, ImageJobResult&);
  std::mutex mutex_;
  std::optional<ImageJobResult> result_;
  std::jthread worker_;
};
} // namespace vecto::ui::windows
