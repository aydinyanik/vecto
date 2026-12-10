#pragma once
// PASS-002: numbered EXR frames placed as one clip. See docs/slices/PASS-002-exr-sequences.md.
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/image_io/exr_passes.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::application {

// The numbered series a file belongs to: at least two frames of the same name around their
// number whose headers match. A trailing version number (`beauty_v03.exr`) is not a frame number.
struct DetectedImageSequence final {
  std::filesystem::path directory;
  core::ImageSequenceIntent sequence;
  std::size_t frames{};  // Frames of the range, present or not.
  std::filesystem::path first;
};
[[nodiscard]] std::optional<DetectedImageSequence> detect_exr_sequence(const std::filesystem::path& frame, double rate);

// `request` as a clip of the detected frames, starting at source time zero.
[[nodiscard]] core::ImageIntent image_sequence_request(core::ImageIntent request, const DetectedImageSequence& detected);

// A path as UTF-8 text, as locators store it.
[[nodiscard]] inline std::string utf8_path_text(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return std::string(text.begin(), text.end());
}

[[nodiscard]] inline bool is_image_sequence(const core::ImageIntent& image) noexcept {
  return image.video && image.video->editorial && image.video->editorial->sequence;
}

// Update Image: the clip's range follows the frames the folder holds now, from its first frame on.
// An unchanged range and Stop with Error sequences keep their intent.
void refresh_image_sequence_range(core::ImageIntent& image);

// Whether the image's runtime source shows its current pass, alpha and sequence settings.
[[nodiscard]] bool image_sequence_source_current(const core::ImageIntent& image);

// The passes stored by the sequence's first available frame.
[[nodiscard]] std::vector<image_io::ExrPass> image_sequence_passes(const core::ImageIntent& image);

// Single Frame: the still of the frame `image` shows at the timeline time (the frame a missing one
// holds), at the same pass; its source must be read again. Throws when no frame exists there.
[[nodiscard]] core::ImageIntent image_sequence_still(const core::Document& document, core::ImageIntent image,
                                                     double timeline_seconds);

// What an export will show in place of missing frames: one line for each shown clip that holds or
// skips some (Stop with Error refuses instead), with the frames named.
[[nodiscard]] inline std::vector<std::string> image_sequence_export_warnings(const core::Document& document) {
  std::vector<std::string> warnings;
  for (const auto& image : document.raster.images()) {
    if (!is_image_sequence(image) || !image.video_source || core::image_pass_deferred(document, image)) continue;
    const auto mode = image.video->editorial->sequence->missing;
    const auto report = image.video_source->sequence_report();
    if (mode == core::ImageSequenceMissing::error || !report || report->missing.empty()) continue;
    std::string frames;
    for (std::size_t n = 0; n < std::min<std::size_t>(report->missing.size(), 6); ++n)
      frames += (n ? ", " : "") + std::to_string(report->missing[n]);
    if (report->missing.size() > 6) frames += ", …";
    const auto& sequence = *image.video->editorial->sequence;
    auto line = sequence.prefix + "####" + sequence.suffix + ": " + std::to_string(report->missing.size()) + " missing frames (" + frames + ") " +
        (mode == core::ImageSequenceMissing::hold ? "hold the previous frame" : "stay transparent");
    if (std::ranges::find(warnings, line) == warnings.end()) warnings.push_back(std::move(line));
  }
  return warnings;
}

// The same frames at another rate, keeping the frames the clip's trim selects. The image needs a
// new source for the rate.
inline void set_image_sequence_rate(core::ImageIntent& image, double rate) {
  auto& video = *image.video;
  auto& sequence = *video.editorial->sequence;
  const double scale = sequence.rate / rate;
  sequence.rate = rate;
  video.frames_per_second = rate / sequence.frame_step;
  video.duration_seconds *= scale;
  video.source_in *= scale;
  video.source_out *= scale;
  image.video_source.reset();
}

}  // namespace vecto::application
