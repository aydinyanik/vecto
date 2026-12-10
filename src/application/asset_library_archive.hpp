#pragma once
#include <filesystem>
#include <stop_token>

namespace vecto::application::asset_library_detail {
// Private, versioned, streaming library container; all entries are regular files.
void write_library_archive(const std::filesystem::path& directory,
    const std::filesystem::path& file, std::stop_token);
void read_library_archive(const std::filesystem::path& file,
    const std::filesystem::path& directory, std::stop_token);
void check_exchange_cancelled(std::stop_token);
struct ExchangeTemporary final {
  std::filesystem::path path;
  ~ExchangeTemporary() { std::error_code ignored; std::filesystem::remove_all(path, ignored); }
};
}  // namespace vecto::application::asset_library_detail
