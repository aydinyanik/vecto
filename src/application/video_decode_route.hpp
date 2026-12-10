#pragma once
#include <filesystem>

namespace vecto::application {
// True when the bundled libraries open the container and include a decoder for
// the video stream the in-process decoder would select.
bool bundled_video_decodes(const std::filesystem::path& source);
// Chooses one source's decoder once, when it opens: empty selects the bundled
// in-process libraries, otherwise the external ffmpeg executable. Bundled without
// an external installation, or when the built-in decoder preference is on and the
// bundled libraries decode the file.
std::filesystem::path video_decode_executable(const std::filesystem::path& source);
} // namespace vecto::application
