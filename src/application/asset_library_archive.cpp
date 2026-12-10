#include "asset_library_archive.hpp"
#include "asset_library_internal.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string_view>

namespace vecto::application::asset_library_detail {
namespace {
constexpr std::string_view signature = "VECTO-LIBRARY-1\n";
constexpr std::uint64_t max_bytes = 64ULL * 1024 * 1024 * 1024;
constexpr std::uint64_t max_entries = 250000;
void require(bool ok) { if (!ok) throw std::runtime_error("Invalid, incomplete or oversized Vecto library pack"); }
void number(std::ostream& out, std::uint64_t value) {
  for (unsigned i = 0; i < 8; ++i) { out.put(static_cast<char>(value & 255)); value >>= 8; }
  require(bool(out));
}
std::uint64_t number(std::istream& input) {
  std::uint64_t value{};
  for (unsigned i = 0; i < 8; ++i) {
    const auto byte = input.get(); require(byte != std::char_traits<char>::eof());
    value |= static_cast<std::uint64_t>(static_cast<unsigned char>(byte)) << (i * 8);
  }
  return value;
}
void hash_bytes(std::uint64_t& hash, std::string_view bytes) {
  for (unsigned char byte : bytes) { hash ^= byte; hash *= 1099511628211ULL; }
}
std::uint64_t transfer(std::istream& input, std::ostream& output, std::uint64_t size,
    std::string_view name, std::stop_token stop) {
  std::uint64_t hash = 14695981039346656037ULL;
  hash_bytes(hash, name);
  std::array<char, 64 * 1024> buffer{};
  while (size) {
    check_exchange_cancelled(stop);
    const auto count = static_cast<std::streamsize>(std::min<std::uint64_t>(buffer.size(), size));
    input.read(buffer.data(), count); require(bool(input));
    output.write(buffer.data(), count); require(bool(output));
    hash_bytes(hash, {buffer.data(), static_cast<std::size_t>(count)});
    size -= static_cast<std::uint64_t>(count);
  }
  return hash;
}
std::filesystem::path checked_path(const std::string& name) {
  require(!name.empty() && name.size() <= 1024 && name.find('/') != std::string::npos && name.front() != '/');
  require(name.find_first_of("\\:*?\"<>|") == std::string::npos);
  require(std::ranges::none_of(name, [](unsigned char c) { return c < 32 || c == 127; }));
  std::size_t start{};
  while (start < name.size()) {
    auto end = name.find('/', start); if (end == std::string::npos) end = name.size();
    auto part = name.substr(start, end - start);
    require(!part.empty() && part != "." && part != ".." && part.back() != '.' && part.back() != ' ');
    part = part.substr(0, part.find('.'));
    for (auto& c : part) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    require(part != "CON" && part != "PRN" && part != "AUX" && part != "NUL" &&
        !(part.size() == 4 && (part.starts_with("COM") || part.starts_with("LPT")) && part[3] >= '0' && part[3] <= '9'));
    start = end + 1;
  }
  require(name.back() != '/');
  return path_of(name);
}
std::string folded(std::string name) {
  for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return name;
}
void budget(std::uint64_t size, std::uint64_t& total, const std::filesystem::path& path) {
  require(size <= max_bytes - total);
  // Bound text manifests before any parser allocates their strings.
  if (path.extension() == ".info") require(size <= 16 * 1024 * 1024);
  total += size;
}
}  // namespace

void check_exchange_cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Library exchange cancelled");
}

void write_library_archive(const std::filesystem::path& staged, const std::filesystem::path& file,
    std::stop_token stop) {
  // Staged resources (collected fonts, icon packs) can nest past MAX_PATH on Windows.
  const auto directory = io_path(staged);
  std::vector<std::filesystem::path> files;
  std::set<std::string> names;
  std::uint64_t total{};
  for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
    check_exchange_cancelled(stop);
    require(!entry.is_symlink());
    if (entry.is_directory()) continue;
    require(entry.is_regular_file() && files.size() < max_entries);
    const auto encoded = entry.path().lexically_relative(directory).generic_u8string();
    const std::string name(encoded.begin(), encoded.end());
    const auto relative = checked_path(name);
    require(names.insert(folded(name)).second);
    budget(entry.file_size(), total, relative);
    files.push_back(relative);
  }
  require(!files.empty());
  std::ranges::sort(files);
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << signature; number(out, files.size());
  for (const auto& relative : files) {
    check_exchange_cancelled(stop);
    // \\?\ paths accept only backslash separators.
    const auto source = (directory / relative).make_preferred();
    const auto size = std::filesystem::file_size(source);
    const auto modified = std::filesystem::last_write_time(source);
    auto name = relative.generic_u8string();
    const std::string encoded(name.begin(), name.end());
    number(out, encoded.size()); out << encoded; number(out, size);
    std::ifstream input(source, std::ios::binary);
    number(out, transfer(input, out, size, encoded, stop));
    require(size == std::filesystem::file_size(source) && modified == std::filesystem::last_write_time(source));
  }
  out.close(); require(bool(out));
}

void read_library_archive(const std::filesystem::path& file, const std::filesystem::path& staging,
    std::stop_token stop) {
  const auto directory = io_path(staging);
  std::ifstream input(file, std::ios::binary);
  std::string magic(signature.size(), '\0'); input.read(magic.data(), static_cast<std::streamsize>(magic.size()));
  require(magic == signature);
  const auto count = number(input); require(count > 0 && count <= max_entries);
  std::set<std::string> names;
  std::uint64_t total{};
  for (std::uint64_t i = 0; i < count; ++i) {
    check_exchange_cancelled(stop);
    const auto length = number(input); require(length > 0 && length <= 1024);
    std::string name(static_cast<std::size_t>(length), '\0');
    input.read(name.data(), static_cast<std::streamsize>(length)); require(bool(input));
    const auto relative = checked_path(name);
    require(names.insert(folded(name)).second);
    const auto size = number(input); budget(size, total, relative);
    const auto target = (directory / relative).make_preferred();
    require(!std::filesystem::exists(target));
    std::filesystem::create_directories(target.parent_path());
    std::ofstream output(target, std::ios::binary);
    const auto checksum = transfer(input, output, size, name, stop);
    output.close(); require(bool(output) && checksum == number(input));
  }
  require(input.peek() == std::char_traits<char>::eof());
}
}  // namespace vecto::application::asset_library_detail
