#pragma once

// Image Texture frame ranges (docs/features/shader-graph.md 5.5): a numbered image file
// ("wood_0012.png") stands for the series of files that differ only in that number. The node's
// timing settings pick the file number shown at each document frame; the frames are read from
// disk on demand into a bounded cache, never stored in the document.

#include "vecto/core/image_intent.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace vecto::core {

// Frame: one file per document frame. Time: Frame Rate files per second of document time.
// Range: every play fits between Range Start and Range End, stretched or compressed.
enum class TextureSequenceTiming : std::uint8_t { frame, time, range };

struct TextureSequenceSettings final {
    TextureSequenceTiming timing{TextureSequenceTiming::frame};
    std::int64_t range_start{};
    std::int64_t range_end{100};
    // Repetitions after the first play; the last file holds after the final one.
    std::int64_t loops{};
    std::int64_t frame_start{};
    std::int64_t frame_end{};
    std::int64_t frame_rate{24};
    // Shifts which file of Frame Start..Frame End plays first, wrapping inside the range.
    std::int64_t start_offset{};
};

// The file number shown at document `frame` of a timeline running at `fps` frames per second.
// Before the start the first file shows; after the last play the last file holds.
[[nodiscard]] std::int64_t texture_sequence_number(const TextureSequenceSettings&, double frame,
                                                   double fps) noexcept;

// A file name split around its last run of digits: "wood_0012.png" is "wood_", 12, "0012",
// ".png". None when the name has no digits before its extension.
struct TextureSequenceName final {
    std::string prefix;
    std::string digits;
    std::string suffix;
    std::int64_t number{};
};
[[nodiscard]] std::optional<TextureSequenceName> texture_sequence_name(std::string_view file_name);

// The first and last numbers of the series `file` belongs to, from the files its folder holds
// now. None when the name has no number or the folder cannot be read.
[[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> texture_sequence_range(
    const std::filesystem::path& file);

// The bytes of file `number` of the series `file` belongs to, read once and kept in a bounded
// cache while unchanged on disk. Null when that file is missing or unreadable. `revision`
// receives a name for the file's current contents (path, size and modification time).
[[nodiscard]] std::shared_ptr<const ImageOriginal> texture_sequence_frame(const std::filesystem::path& file,
                                                                          std::int64_t number,
                                                                          std::string& revision);

// Reload: drops every cached frame of the series `file` belongs to.
void forget_texture_sequence(const std::filesystem::path& file);

}  // namespace vecto::core
