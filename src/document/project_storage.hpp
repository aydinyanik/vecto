#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <map>
#include <string>
#include <string_view>
namespace vecto::core::project_storage {
using Files = std::map<std::string, std::string, std::less<>>;
inline constexpr std::uint64_t max_entry = 4ULL * 1024 * 1024 * 1024;
inline constexpr std::uint64_t max_project = 64ULL * 1024 * 1024 * 1024;
void require(bool value, std::string_view message = "Invalid or incomplete Vecto project");
void number(std::ostream& out, std::uint64_t value, unsigned bytes);
std::uint64_t number(std::istream& in, unsigned bytes);
std::string read_bytes(std::istream& in, std::uint64_t size);
std::string read_file(const std::filesystem::path& path);
std::string digest(std::string_view bytes);
void write_durable(const std::filesystem::path& path, const std::function<void(std::ostream&)>& write);
void write_zip(std::ostream& out, const Files& files);
Files read_zip(std::istream& in);
}
