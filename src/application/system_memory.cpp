#include "vecto/core/system_memory.hpp"
#include "vecto/core/image_limits.hpp"
#include <algorithm>
#include <fstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace vecto::core {
SystemMemory system_memory() {
#ifdef _WIN32
  MEMORYSTATUSEX status{};
  status.dwLength = sizeof(status);
  if (GlobalMemoryStatusEx(&status)) return {status.ullTotalPhys, status.ullAvailPhys};
#else
  SystemMemory memory{};
  std::ifstream info("/proc/meminfo"); std::string name, rest; std::uint64_t kib{};
  while (info >> name >> kib) {
    std::getline(info, rest);
    if (name == "MemTotal:") memory.total = kib * 1024;
    if (name == "MemAvailable:") memory.available = kib * 1024;
  }
  if (memory.total && memory.available) return memory;
  const auto total = sysconf(_SC_PHYS_PAGES), pages = sysconf(_SC_AVPHYS_PAGES), size = sysconf(_SC_PAGESIZE);
  if (total > 0 && pages > 0 && size > 0) return {std::uint64_t(total) * size, std::uint64_t(pages) * size};
#endif
  return {2ULL << 30, 1ULL << 30};
}

namespace {
std::uint64_t memory_limit(std::uint64_t held, const SystemMemory& memory, std::uint64_t margin) {
  const auto reserve = std::max<std::uint64_t>(4ULL << 30, memory.total / 8);
  const auto installed = memory.total > reserve ? memory.total - reserve : memory.total / 2;
  const auto usable = held + memory.available;
  return std::min(installed, usable > margin ? usable - margin : 0);
}
} // namespace

std::uint64_t automatic_memory_margin(const SystemMemory& memory) {
  if (memory.reclaim_signal) return 1ULL << 30;
  return std::max<std::uint64_t>(2ULL << 30, memory.total / 32);
}
std::uint64_t automatic_source_memory_margin(const SystemMemory& memory) {
  return automatic_memory_margin(memory) * 2;
}
std::uint64_t automatic_memory_limit(std::uint64_t held, const SystemMemory& memory) {
  return memory_limit(held, memory, automatic_memory_margin(memory));
}
std::uint64_t automatic_source_memory_limit(std::uint64_t held, const SystemMemory& memory) {
  return memory_limit(held, memory, automatic_source_memory_margin(memory));
}

namespace image_limits {
namespace {
std::size_t installed_share(std::size_t floor, unsigned divisor) {
  static const auto total = system_memory().total;
  return std::max<std::size_t>(floor, std::size_t(total / divisor));
}
} // namespace
std::size_t decoded_budget() { return installed_share(2048ULL << 20, 2); }
std::size_t retained_source_budget() { return installed_share(2304ULL << 20, 4); }
std::string budget_text(std::size_t bytes) {
  return bytes >= (10ULL << 30) ? std::to_string(bytes >> 30) + " GiB" : std::to_string(bytes >> 20) + " MiB";
}
} // namespace image_limits
} // namespace vecto::core
