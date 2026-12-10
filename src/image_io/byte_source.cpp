#include "byte_source.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace vecto::image_io::detail {
namespace {
[[noreturn]] void unreadable() { throw std::runtime_error("Missing or unreadable source — use Relink Image to repair"); }
[[noreturn]] void truncated() { throw std::runtime_error("Image source ends early or changed while reading"); }
#ifdef _WIN32
HANDLE native(std::uintptr_t handle) noexcept { return reinterpret_cast<HANDLE>(handle); }
#endif
}  // namespace

std::vector<std::uint8_t> ByteSource::bytes(std::uint64_t offset, std::size_t count) const {
  std::vector<std::uint8_t> result(count);
  read_exact(offset, result);
  return result;
}

void MemorySource::read_exact(std::uint64_t offset, std::span<std::uint8_t> out) const {
  if (offset > bytes_.size() || out.size() > bytes_.size() - offset) truncated();
  if (!out.empty()) std::memcpy(out.data(), bytes_.data() + offset, out.size());
}

FileSource::FileSource(const std::filesystem::path& path) {
#ifdef _WIN32
  const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  handle_ = reinterpret_cast<std::uintptr_t>(handle);
  LARGE_INTEGER size{};
  if (handle == INVALID_HANDLE_VALUE || !GetFileSizeEx(handle, &size)) { close(); unreadable(); }
  size_ = std::uint64_t(size.QuadPart);
#else
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  handle_ = fd < 0 ? ~std::uintptr_t{} : std::uintptr_t(fd);
  struct stat info{};
  if (fd < 0 || ::fstat(fd, &info) != 0) { close(); unreadable(); }
  size_ = std::uint64_t(info.st_size);
#endif
}

void FileSource::close() noexcept {
  if (handle_ == ~std::uintptr_t{}) return;
#ifdef _WIN32
  if (native(handle_) != INVALID_HANDLE_VALUE) CloseHandle(native(handle_));
#else
  ::close(int(handle_));
#endif
  handle_ = ~std::uintptr_t{};
}

std::int64_t FileSource::read(void* buffer, std::uint64_t size, std::uint64_t offset) const noexcept {
  auto* out = static_cast<char*>(buffer);
  std::uint64_t done{};
  while (done < size) {
#ifdef _WIN32
    OVERLAPPED at{};
    at.Offset = DWORD(offset + done); at.OffsetHigh = DWORD((offset + done) >> 32);
    DWORD count{};
    if (!ReadFile(native(handle_), out + done, DWORD(std::min<std::uint64_t>(size - done, 1U << 30)), &count, &at))
      return GetLastError() == ERROR_HANDLE_EOF ? std::int64_t(done) : -1;
#else
    const auto count = ::pread(int(handle_), out + done, std::size_t(std::min<std::uint64_t>(size - done, 1U << 30)),
                               off_t(offset + done));
    if (count < 0) { if (errno == EINTR) continue; return -1; }
#endif
    if (count == 0) break;
    done += std::uint64_t(count);
  }
  return std::int64_t(done);
}

void FileSource::read_exact(std::uint64_t offset, std::span<std::uint8_t> out) const {
  const auto count = read(out.data(), out.size(), offset);
  if (count < 0) unreadable();
  if (std::uint64_t(count) != out.size()) truncated();
}

}  // namespace vecto::image_io::detail
