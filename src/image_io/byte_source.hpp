#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace vecto::image_io::detail {

// The bytes of an image source, read at positions: in memory, or from its file where it lies
// (a source over image_limits::resident_source_bytes is not copied into memory).
class ByteSource {
 public:
  virtual ~ByteSource() = default;
  [[nodiscard]] virtual std::uint64_t size() const noexcept = 0;
  // Fills `out` from `offset`; throws when the source ends first or cannot be read.
  virtual void read_exact(std::uint64_t offset, std::span<std::uint8_t> out) const = 0;
  // The whole source when it is held in memory; empty for a file.
  [[nodiscard]] virtual std::span<const std::uint8_t> memory() const noexcept { return {}; }
  // `count` bytes from `offset` as a new buffer.
  [[nodiscard]] std::vector<std::uint8_t> bytes(std::uint64_t offset, std::size_t count) const;
};

class MemorySource final : public ByteSource {
 public:
  explicit MemorySource(std::span<const std::uint8_t> bytes) noexcept : bytes_(bytes) {}
  std::uint64_t size() const noexcept override { return bytes_.size(); }
  void read_exact(std::uint64_t offset, std::span<std::uint8_t> out) const override;
  std::span<const std::uint8_t> memory() const noexcept override { return bytes_; }

 private:
  std::span<const std::uint8_t> bytes_;
};

// Positioned reads of a source file (pread, or ReadFile at an offset), safe from every decode
// thread at once: a large source is read where it lies instead of copied into memory first.
class FileSource final : public ByteSource {
 public:
  explicit FileSource(const std::filesystem::path& path);
  ~FileSource() override { close(); }
  FileSource(const FileSource&) = delete;
  FileSource& operator=(const FileSource&) = delete;
  std::uint64_t size() const noexcept override { return size_; }
  void read_exact(std::uint64_t offset, std::span<std::uint8_t> out) const override;
  // Bytes read (fewer only at the end of the file), or -1.
  std::int64_t read(void* buffer, std::uint64_t size, std::uint64_t offset) const noexcept;

 private:
  void close() noexcept;
  std::uintptr_t handle_{~std::uintptr_t{}};  // HANDLE on Windows, file descriptor elsewhere.
  std::uint64_t size_{};
};

}  // namespace vecto::image_io::detail
