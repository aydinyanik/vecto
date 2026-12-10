#pragma once
#include <filesystem>
#include <string_view>

namespace vecto::application {
// Local application preference, never document intent. Empty means bundled.
std::filesystem::path external_video_directory();
void set_external_video_directory(std::filesystem::path);
// Local application preference, on by default: with an external installation,
// files the bundled libraries decode still decode in process (faster).
bool builtin_video_decoder_preferred();
void set_builtin_video_decoder_preferred(bool);
// Only explicit absolute installations or tools beside the application; never PATH.
std::filesystem::path video_executable(std::string_view tool);
void validate_video_directory(const std::filesystem::path&);
} // namespace vecto::application
