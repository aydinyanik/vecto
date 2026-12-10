#include "runtime_files.hpp"

#include <array>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace vecto::solid {
namespace {
#if defined(_WIN32)
std::filesystem::path executable_directory() {
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    if (length == 0) return std::filesystem::current_path();
    if (length < buffer.size()) return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
    buffer.resize(buffer.size() * 2);
  }
}
#else
// The link already names the real file. Reading it, instead of resolving it again, keeps
// working after a rebuild replaces the binary of a running instance: the kernel then
// marks only the file name as deleted, and the directory stays right.
std::filesystem::path executable_directory() {
  return std::filesystem::read_symlink("/proc/self/exe").parent_path();
}
#endif
bool present(const std::filesystem::path& path) {
  std::error_code error;
  return std::filesystem::exists(path, error);
}
}

std::filesystem::path solid_runtime_path(std::string_view relative) {
  const auto directory = executable_directory();
  const std::array candidates{directory / relative, directory / ".." / VECTO_SOLID_LIBDIR / "vecto" / relative,
      directory / ".." / VECTO_SOLID_DATADIR / "vecto" / relative};
  for (const auto& candidate : candidates)
    if (present(candidate)) return candidate.lexically_normal();
  return candidates.front();
}

std::filesystem::path solid_asset_directory() {
  const auto directory = executable_directory();
  const auto shared = (directory / ".." / VECTO_SOLID_DATADIR / "vecto").lexically_normal();
  if (!present(directory / "environment-presets") && present(shared / "environment-presets")) return shared;
  return directory;
}
}
