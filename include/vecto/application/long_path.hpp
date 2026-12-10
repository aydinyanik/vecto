#pragma once

#include <filesystem>

namespace vecto::application {

// The form of a path to hand to file APIs when it may nest deeply (icon packs, collected
// resources). On Windows this is the \\?\ long form, which lifts the 260-character MAX_PATH
// limit; elsewhere it is the path itself. Stored and displayed paths keep their ordinary form.
inline std::filesystem::path long_path(const std::filesystem::path& path) {
#ifdef _WIN32
  if (path.empty() || path.native().starts_with(LR"(\\?\)")) return path;
  const auto native = std::filesystem::absolute(path).lexically_normal().make_preferred().native();
  if (native.starts_with(LR"(\\)")) return std::wstring(LR"(\\?\UNC\)") + native.substr(2);
  return std::wstring(LR"(\\?\)") + native;
#else
  return path;
#endif
}

}  // namespace vecto::application
