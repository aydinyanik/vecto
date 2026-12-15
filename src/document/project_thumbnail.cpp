#include "project_thumbnail.hpp"

#include <fstream>
#include <istream>
#include <limits>
#include <system_error>

namespace vecto::core::project_storage {

namespace {

constexpr std::uint32_t local_header_signature = 0x04034b50;
constexpr std::uint32_t zip64_size_marker = 0xffffffff;
constexpr std::uint16_t zip64_extra_tag = 1;

// Little-endian unsigned field of `bytes` bytes; nothing at end of file.
std::optional<std::uint64_t> field(std::istream& in, unsigned bytes) {
  std::uint64_t value{};
  for (unsigned i = 0; i < bytes; ++i) {
    const auto byte = in.get();
    if (byte == std::char_traits<char>::eof()) return std::nullopt;
    value |= static_cast<std::uint64_t>(byte) << (8 * i);
  }
  return value;
}

std::optional<std::string> read_bytes(std::istream& in, std::uint64_t size) {
  std::string data(static_cast<std::size_t>(size), '\0');
  if (!in.read(data.data(), static_cast<std::streamsize>(size))) return std::nullopt;
  return data;
}

// Folder projects keep their thumbnail as a plain file beside the manifest.
std::optional<std::string> read_sibling(const std::filesystem::path& project) {
  const auto file = project.parent_path() / thumbnail_name;
  std::error_code error;
  const auto size = std::filesystem::file_size(file, error);
  if (error || size == 0 || size > max_thumbnail_bytes) return std::nullopt;
  std::ifstream in(file, std::ios::binary);
  if (!in) return std::nullopt;
  return read_bytes(in, size);
}

}  // namespace

std::optional<std::string> read_archive_thumbnail(std::istream& in) {
  try {
    // Walk the local entry headers. Vecto writes ZIP64 STORE entries, but any
    // stored (uncompressed) entry of the right name is accepted.
    auto signature = field(in, 4);
    while (signature && *signature == local_header_signature) {
      const auto version = field(in, 2), flags = field(in, 2), method = field(in, 2);
      const auto time = field(in, 2), date = field(in, 2), checksum = field(in, 4);
      auto compressed = field(in, 4), size = field(in, 4);
      const auto name_length = field(in, 2), extra_length = field(in, 2);
      if (!version || !flags || !method || !time || !date || !checksum || !compressed || !size ||
          !name_length || !extra_length)
        return std::nullopt;
      const auto name = read_bytes(in, *name_length);
      const auto extra = read_bytes(in, *extra_length);
      if (!name || !extra) return std::nullopt;
      // ZIP64 extra field: original size first, then compressed size.
      const auto byte = [&extra](std::size_t index) {
        return static_cast<std::uint64_t>(static_cast<unsigned char>((*extra)[index]));
      };
      for (std::size_t at = 0; at + 4 <= extra->size();) {
        const auto tag = byte(at) | byte(at + 1) << 8;
        const auto length = static_cast<std::size_t>(byte(at + 2) | byte(at + 3) << 8);
        const auto end = at + 4 + length;
        if (end > extra->size()) break;
        if (tag == zip64_extra_tag) {
          std::size_t offset = at + 4;
          const auto take = [&]() {
            std::uint64_t value{};
            for (std::size_t i = 0; i < 8; ++i) value |= byte(offset + i) << (8 * i);
            offset += 8;
            return value;
          };
          if (*size == zip64_size_marker && offset + 8 <= end) size = take();
          if (*compressed == zip64_size_marker && offset + 8 <= end) compressed = take();
        }
        at = end;
      }
      // A data descriptor (flag bit 3) leaves the sizes unknown here.
      if ((*flags & 0x8) != 0 || *compressed == zip64_size_marker) return std::nullopt;
      if (*name == thumbnail_name) {
        if (*method != 0 || *compressed != *size || *size == 0 || *size > max_thumbnail_bytes)
          return std::nullopt;
        return read_bytes(in, *size);
      }
      if (*compressed > static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max()) ||
          !in.seekg(static_cast<std::streamoff>(*compressed), std::ios::cur))
        return std::nullopt;
      signature = field(in, 4);
    }
    return std::nullopt;
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<std::string> read_thumbnail(const std::filesystem::path& project) {
  try {
    std::ifstream in(project, std::ios::binary);
    if (!in) return std::nullopt;
    const auto signature = field(in, 4);
    if (!signature) return std::nullopt;
    if (*signature != local_header_signature) return read_sibling(project);
    if (!in.seekg(0)) return std::nullopt;
    return read_archive_thumbnail(in);
  } catch (...) {
    return std::nullopt;
  }
}

}  // namespace vecto::core::project_storage
