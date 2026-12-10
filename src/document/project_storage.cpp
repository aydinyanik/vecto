#include "project_storage.hpp"
#include "vecto/color/icc.hpp"
#include "vecto/core/document_value_types.hpp"
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
namespace vecto::core::project_storage {
void require(bool value, std::string_view message) {
  if (!value) throw std::runtime_error(std::string(message));
}
void number(std::ostream& out, std::uint64_t value, unsigned bytes) {
  for (unsigned i = 0; i < bytes; ++i) { out.put(static_cast<char>(value & 255)); value >>= 8; }
  require(bool(out), "Cannot write project data");
}
std::uint64_t number(std::istream& in, unsigned bytes) {
  std::uint64_t value{};
  for (unsigned i = 0; i < bytes; ++i) {
    const auto c = in.get(); require(c != std::char_traits<char>::eof());
    value |= std::uint64_t(static_cast<unsigned char>(c)) << (8 * i);
  }
  return value;
}
std::string read_bytes(std::istream& in, std::uint64_t size) {
  require(size <= max_entry, "Project entry exceeds the 4 GiB limit");
  const auto position = in.tellg();
  require(position >= 0);
  in.seekg(0, std::ios::end); const auto end = in.tellg();
  require(end >= position && size <= static_cast<std::uint64_t>(end - position),
          "Project still syncing or incomplete: truncated data");
  in.seekg(position);
  std::string bytes(static_cast<std::size_t>(size), '\0');
  in.read(bytes.data(), static_cast<std::streamsize>(size)); require(bool(in));
  return bytes;
}
std::string read_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  require(bool(in), "Project still syncing or incomplete: a required file is missing");
  const auto end = in.tellg(); require(end >= 0); in.seekg(0);
  return read_bytes(in, static_cast<std::uint64_t>(end));
}
std::string digest(std::string_view bytes) {
  return color::icc::sha256_hex({reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
}
namespace {
void sync_file(const std::filesystem::path& path) {
#ifdef _WIN32
  const auto handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  require(handle != INVALID_HANDLE_VALUE, "Cannot open saved data for durable flush");
  const bool ok = FlushFileBuffers(handle) != 0;
  CloseHandle(handle); require(ok, "Cannot durably flush saved data");
#else
  const int fd = ::open(path.c_str(), O_RDWR);
  require(fd >= 0, "Cannot open saved data for durable flush");
#ifdef __APPLE__
  const int result = ::fcntl(fd, F_FULLFSYNC);
#else
  const int result = ::fsync(fd);
#endif
  const int closed = ::close(fd);
  require(result == 0 && closed == 0, "Cannot durably flush saved data");
#endif
}
void sync_directory(const std::filesystem::path& path) {
#ifndef _WIN32
  const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY);
  require(fd >= 0, "Cannot open project directory for durable flush");
  const int result = ::fsync(fd);
  const int closed = ::close(fd);
  require(result == 0 && closed == 0, "Cannot durably flush project directory");
#else
  (void)path;
#endif
}
}
void write_durable(const std::filesystem::path& path, const std::function<void(std::ostream&)>& write) {
  auto temporary = path; temporary += "." + make_uuid_v7().text() + ".tmp";
  try {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    require(bool(out), "Cannot create temporary project file");
    write(out); out.flush(); require(bool(out), "Cannot write temporary project file");
    out.close(); require(bool(out), "Cannot close temporary project file");
    sync_file(temporary);
#ifdef _WIN32
    require(MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0,
            "Cannot replace saved project file");
#else
    std::filesystem::rename(temporary, path);
#endif
    const auto parent = path.has_parent_path() ? path.parent_path() : std::filesystem::path{"."};
    sync_directory(parent);
    // A newly created project directory must itself be persisted in its parent.
    if (parent.has_parent_path()) sync_directory(parent.parent_path());
  } catch (...) {
    std::error_code ignored; std::filesystem::remove(temporary, ignored); throw;
  }
}
}
