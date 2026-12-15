#include "project_storage.hpp"
#include "project_thumbnail.hpp"
#include <array>
#include <istream>
#include <ostream>
#include <vector>

namespace vecto::core::project_storage {
namespace {
constexpr auto crc_table() {
  std::array<std::uint32_t, 256> table{};
  for (std::uint32_t i = 0; i < 256; ++i) {
    auto v = i;
    for (int bit = 0; bit < 8; ++bit) v = (v >> 1) ^ ((v & 1) ? 0xedb88320U : 0U);
    table[i] = v;
  }
  return table;
}
std::uint32_t crc(std::string_view data) {
  static constexpr auto table = crc_table();
  std::uint32_t value = 0xffffffffU;
  for (unsigned char byte : data) value = table[(value ^ byte) & 255] ^ (value >> 8);
  return value ^ 0xffffffffU;
}
struct Entry { std::string name; std::uint64_t size{}, offset{}; std::uint32_t checksum{}; };
void name_check(std::string_view name) {
  require(name == "Project.vecto" || name == thumbnail_name || (name.starts_with("Paint/") && name.ends_with(".vtp") &&
    name.size() == 74 && name.substr(6, 64).find_first_not_of("0123456789abcdef") == std::string_view::npos) ||
    (name.starts_with("Images/") && name.ends_with(".bin") && name.size()==75 &&
     name.substr(7,64).find_first_not_of("0123456789abcdef")==std::string_view::npos),
    "Unsupported project archive entry");
}
void bytes(std::ostream& out, std::string_view data) {
  out.write(data.data(), static_cast<std::streamsize>(data.size())); require(bool(out));
}
}
// ZIP64 STORE: no compression or data descriptors; offsets and sizes are explicit.
void write_zip(std::ostream& out, const Files& files) {
  require(files.size() <= 100000);
  std::vector<Entry> entries;
  std::uint64_t total{};
  for (const auto& [name, data] : files) {
    name_check(name); require(data.size() <= max_entry && data.size() <= max_project - total);
    total += data.size();
    Entry e{name, data.size(), static_cast<std::uint64_t>(out.tellp()), crc(data)};
    number(out, 0x04034b50, 4); number(out, 45, 2); number(out, 0, 2); number(out, 0, 2);
    number(out, 0, 2); number(out, 33, 2); number(out, e.checksum, 4);
    number(out, 0xffffffff, 4); number(out, 0xffffffff, 4);
    number(out, name.size(), 2); number(out, 20, 2); bytes(out, name);
    number(out, 1, 2); number(out, 16, 2); number(out, e.size, 8); number(out, e.size, 8);
    bytes(out, data); entries.push_back(std::move(e));
  }
  const auto directory = static_cast<std::uint64_t>(out.tellp());
  for (const auto& e : entries) {
    number(out, 0x02014b50, 4); number(out, 45, 2); number(out, 45, 2);
    number(out, 0, 2); number(out, 0, 2); number(out, 0, 2); number(out, 33, 2);
    number(out, e.checksum, 4); number(out, 0xffffffff, 4); number(out, 0xffffffff, 4);
    number(out, e.name.size(), 2); number(out, 28, 2); number(out, 0, 2); number(out, 0, 2);
    number(out, 0, 2); number(out, 0, 4); number(out, 0xffffffff, 4); bytes(out, e.name);
    number(out, 1, 2); number(out, 24, 2); number(out, e.size, 8); number(out, e.size, 8); number(out, e.offset, 8);
  }
  const auto end = static_cast<std::uint64_t>(out.tellp());
  number(out, 0x06064b50, 4); number(out, 44, 8); number(out, 45, 2); number(out, 45, 2);
  number(out, 0, 4); number(out, 0, 4); number(out, entries.size(), 8); number(out, entries.size(), 8);
  number(out, end - directory, 8); number(out, directory, 8);
  number(out, 0x07064b50, 4); number(out, 0, 4); number(out, end, 8); number(out, 1, 4);
  number(out, 0x06054b50, 4); number(out, 0, 2); number(out, 0, 2);
  number(out, 65535, 2); number(out, 65535, 2); number(out, 0xffffffff, 4); number(out, 0xffffffff, 4); number(out, 0, 2);
}
Files read_zip(std::istream& in) {
  Files files;
  std::vector<Entry> entries;
  std::uint64_t total{};
  auto signature = number(in, 4);
  while (signature == 0x04034b50) {
    const auto offset = static_cast<std::uint64_t>(in.tellg()) - 4;
    require(entries.size() < 100000);
    require(number(in, 2) == 45 && number(in, 2) == 0 && number(in, 2) == 0,
            "Vecto projects require unencrypted ZIP64 STORE entries");
    (void)number(in, 4);
    const auto checksum = static_cast<std::uint32_t>(number(in, 4));
    require(number(in, 4) == 0xffffffff && number(in, 4) == 0xffffffff);
    const auto length = number(in, 2); require(length <= 128 && number(in, 2) == 20);
    auto name = read_bytes(in, length); name_check(name);
    require(number(in, 2) == 1 && number(in, 2) == 16);
    const auto size = number(in, 8); require(number(in, 8) == size && size <= max_project - total);
    total += size;
    auto data = read_bytes(in, size);
    require(crc(data) == checksum, "Project archive checksum mismatch");
    require(files.emplace(name, std::move(data)).second, "Duplicate project archive entry");
    entries.push_back({std::move(name), size, offset, checksum}); signature = number(in, 4);
  }
  const auto directory = static_cast<std::uint64_t>(in.tellg()) - 4;
  for (const auto& e : entries) {
    require(signature == 0x02014b50);
    require(number(in, 2) == 45 && number(in, 2) == 45 && number(in, 2) == 0 && number(in, 2) == 0);
    (void)number(in, 4); require(number(in, 4) == e.checksum);
    require(number(in, 4) == 0xffffffff && number(in, 4) == 0xffffffff);
    const auto length = number(in, 2);
    require(length == e.name.size() && number(in, 2) == 28 && number(in, 2) == 0 && number(in, 2) == 0);
    (void)number(in, 2); (void)number(in, 4); require(number(in, 4) == 0xffffffff);
    require(read_bytes(in, length) == e.name && number(in, 2) == 1 && number(in, 2) == 24);
    require(number(in, 8) == e.size && number(in, 8) == e.size && number(in, 8) == e.offset);
    signature = number(in, 4);
  }
  const auto end = static_cast<std::uint64_t>(in.tellg()) - 4;
  require(!entries.empty() && signature == 0x06064b50 && number(in, 8) == 44);
  require(number(in, 2) == 45 && number(in, 2) == 45 && number(in, 4) == 0 && number(in, 4) == 0);
  require(number(in, 8) == entries.size() && number(in, 8) == entries.size());
  require(number(in, 8) == end - directory && number(in, 8) == directory);
  require(number(in, 4) == 0x07064b50 && number(in, 4) == 0 && number(in, 8) == end && number(in, 4) == 1);
  require(number(in, 4) == 0x06054b50 && number(in, 2) == 0 && number(in, 2) == 0);
  require(number(in, 2) == 65535 && number(in, 2) == 65535);
  require(number(in, 4) == 0xffffffff && number(in, 4) == 0xffffffff && number(in, 2) == 0);
  require(in.peek() == std::char_traits<char>::eof() && files.contains("Project.vecto"));
  return files;
}
}
