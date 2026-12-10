#include "vecto/application/video_runtime.hpp"
#include "output_video_process.hpp"
#include <atomic>
#include <fstream>
#include <mutex>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace vecto::application {
namespace {
std::mutex preference_mutex;
std::filesystem::path external_directory;
std::atomic<bool> builtin_decoder_preferred{true};
std::filesystem::path tool_name(std::string_view tool) {
  return std::string(tool)
#ifdef _WIN32
      + ".exe"
#endif
      ;
}
}
std::filesystem::path external_video_directory() {
  std::lock_guard lock(preference_mutex); return external_directory;
}
void validate_video_directory(const std::filesystem::path& path) {
  if (path.empty()) return;
  if (!path.is_absolute()) throw std::runtime_error("Choose an absolute FFmpeg installation directory");
  for (const auto* tool : {"ffmpeg", "ffprobe"})
    if (!std::filesystem::is_regular_file(path / tool_name(tool)))
      throw std::runtime_error("The selected directory must contain both ffmpeg and ffprobe executables");
}
void set_external_video_directory(std::filesystem::path path) {
  // A removed installation must fail explicitly rather than change runtimes.
  if (!path.empty() && !path.is_absolute()) throw std::runtime_error("Choose an absolute FFmpeg installation directory");
  std::lock_guard lock(preference_mutex); external_directory = std::move(path);
}
bool builtin_video_decoder_preferred() { return builtin_decoder_preferred.load(); }
void set_builtin_video_decoder_preferred(bool preferred) { builtin_decoder_preferred.store(preferred); }
std::filesystem::path video_executable(std::string_view tool) {
  const auto explicit_path = std::filesystem::path(std::u8string(tool.begin(), tool.end()));
  if (explicit_path.is_absolute()) return explicit_path;
  if (tool != "ffmpeg" && tool != "ffprobe") throw std::runtime_error("Unknown video runtime tool");
  auto directory = external_video_directory();
  if (directory.empty()) {
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) throw std::runtime_error("Could not locate the video runtime");
    path.resize(length); directory = std::filesystem::path(path).parent_path();
#else
    directory = std::filesystem::read_symlink("/proc/self/exe").parent_path();
#endif
  }
  return directory / tool_name(tool);
}
std::string video_process_text(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary); std::string result(16384, '\0');
  stream.read(result.data(), static_cast<std::streamsize>(result.size()));
  result.resize(static_cast<std::size_t>(stream.gcount())); return result;
}
} // namespace vecto::application
