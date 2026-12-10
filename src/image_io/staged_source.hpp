#pragma once
#include "image_io_internal.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>

namespace vecto::image_io::detail {
// Some OIIO plugins require a filename. They receive a private immutable copy of
// the accepted bytes, never the caller's mutable linked file. Destruction removes
// only this object's known file/directory (no recursive cleanup).
class StagedSource final {
 public:
  StagedSource() = default;
  StagedSource(const StagedSource&) = delete;
  StagedSource& operator=(const StagedSource&) = delete;
  ~StagedSource() {
    std::error_code ignored;
    if (!file_.empty()) std::filesystem::remove(file_,ignored);
    if (!directory_.empty()) std::filesystem::remove(directory_,ignored);
  }
  std::string write(std::span<const std::uint8_t> bytes, const std::string& extension,
                    std::stop_token stop) {
    std::random_device random;
    const auto temporary = std::filesystem::temp_directory_path();
    for (int attempt = 0; attempt < 16; ++attempt) {
      const auto candidate = temporary / ("vecto-image-" + std::to_string(random()) +
                                          "-" + std::to_string(random()));
      if (std::filesystem::create_directory(candidate)) { directory_ = candidate; break; }
    }
    if (directory_.empty()) throw std::runtime_error("Unable to reserve image staging directory");
    file_ = directory_ / ("source." + extension);
    std::ofstream output(file_,std::ios::binary);
    constexpr std::size_t chunk = 1024 * 1024;
    for (std::size_t offset = 0; offset < bytes.size(); offset += chunk) {
      cancelled(stop);
      const auto size = std::min(chunk,bytes.size()-offset);
      output.write(reinterpret_cast<const char*>(bytes.data()+offset),static_cast<std::streamsize>(size));
      if (!output) throw std::runtime_error("Image staging write failed");
    }
    output.close();
    if (!output) throw std::runtime_error("Image staging close failed");
    const auto utf8 = file_.u8string();
    return {reinterpret_cast<const char*>(utf8.data()),utf8.size()};
  }
 private:
  std::filesystem::path directory_, file_;
};
}  // namespace vecto::image_io::detail
