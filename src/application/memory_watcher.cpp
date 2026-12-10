#include "vecto/core/memory_watcher.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <condition_variable>
#include <string_view>
#include <utility>

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

namespace vecto::core {
namespace {
using namespace std::chrono_literals;

constexpr auto kInterval = 50ms;
// The kernel takes a few MiB from programs whenever it reclaims. Answering that with a frame would drain
// frames while disk cache is still plentiful (measured at real scale), so it adds up until this much is gone.
constexpr std::uint64_t kReclaimNoticed = 256ULL << 20;
// How long after that disk cache stops counting as room.
constexpr auto kDiskCacheExclusion = 5s;
// Holders recompute their limits when available memory moves this far, not on every reading.
constexpr std::uint64_t kNotifyStep = 256ULL << 20;

std::uint64_t shortfall(std::uint64_t value, std::uint64_t wanted) {
  return value < wanted ? wanted - value : 0;
}

#ifdef __linux__
// The value of the line starting with `name`, or none. /proc files keep one "name value" per line.
std::optional<std::uint64_t> field(std::string_view text, std::string_view name) {
  for (std::size_t at = 0; at < text.size();) {
    const auto end = std::min(text.find('\n', at), text.size());
    const auto line = text.substr(at, end - at);
    at = end + 1;
    if (!line.starts_with(name)) continue;
    const auto digits = line.find_first_of("0123456789", name.size());
    if (digits == std::string_view::npos || digits != line.find_first_not_of(" \t:", name.size())) continue;
    std::uint64_t value{};
    std::from_chars(line.data() + digits, line.data() + line.size(), value);
    return value;
  }
  return std::nullopt;
}

// Keeps both files open and allocates nothing, so a reading stays cheap (about 50 us) and does not
// itself wait for memory when memory is what is short.
class ProcMemory final {
 public:
  ProcMemory()
      : meminfo_(open("/proc/meminfo", O_RDONLY | O_CLOEXEC)),
        vmstat_(open("/proc/vmstat", O_RDONLY | O_CLOEXEC)),
        page_(std::uint64_t(sysconf(_SC_PAGESIZE))) {}

  MemoryReading read() {
    const auto meminfo = contents(meminfo_);
    const auto total = field(meminfo, "MemTotal");
    const auto available = field(meminfo, "MemAvailable");
    const auto free = field(meminfo, "MemFree");
    const auto vmstat = contents(vmstat_);
    // Kernels before 5.8 count only what reached swap.
    auto taken = field(vmstat, "pgsteal_anon");
    if (!taken) taken = field(vmstat, "pswpout");
    if (!total || !available || !free || !taken) return {system_memory(), 0};

    MemoryReading reading;
    reading.memory = {*total * 1024, *available * 1024, *free * 1024, true};
    if (started_) reading.reclaimed = (*taken > taken_ ? *taken - taken_ : 0) * page_;
    started_ = true;
    taken_ = *taken;
    return reading;
  }

 private:
  std::string_view contents(int file) {
    if (file < 0) return {};
    const auto count = pread(file, buffer_.data(), buffer_.size(), 0);
    return count > 0 ? std::string_view(buffer_.data(), std::size_t(count)) : std::string_view{};
  }

  int meminfo_;
  int vmstat_;
  std::uint64_t page_;
  bool started_{};
  std::uint64_t taken_{};
  std::array<char, 32768> buffer_{};
};

std::function<MemoryReading()> system_reader() {
  return [proc = std::make_shared<ProcMemory>()] { return proc->read(); };
}
#else
// No reclaim signal is read here yet (TODO_WINDOWS.md, TODO_MACOS.md): holders keep the larger margin.
std::function<MemoryReading()> system_reader() {
  return [] { return MemoryReading{system_memory(), 0}; };
}
#endif
}  // namespace

std::uint64_t memory_to_release(const MemoryReading& reading, std::uint64_t margin) {
  return std::max(shortfall(reading.memory.available, margin), reading.reclaimed);
}

MemoryWatcher& MemoryWatcher::instance() {
  static MemoryWatcher watcher(Started{}, system_reader());
  return watcher;
}

MemoryWatcher::MemoryWatcher(std::function<MemoryReading()> read)
    : read_(std::move(read)), latest_(read_().memory) {}

MemoryWatcher::MemoryWatcher(Started, std::function<MemoryReading()> read) : MemoryWatcher(std::move(read)) {
  thread_ = std::jthread([this](std::stop_token stop) { run(std::move(stop)); });
}

MemoryWatcher::~MemoryWatcher() = default;

void MemoryWatcher::run(std::stop_token stop) {
  std::mutex mutex;
  std::condition_variable_any never;
  std::unique_lock lock(mutex);
  while (!stop.stop_requested()) {
    never.wait_for(lock, stop, kInterval, [] { return false; });
    if (!stop.stop_requested()) tick();
  }
}

SystemMemory MemoryWatcher::latest() const {
  std::lock_guard lock(latest_mutex_);
  return latest_;
}

void MemoryWatcher::tick() {
  auto reading = read_();
  const auto now = std::chrono::steady_clock::now();
  reclaimed_unanswered_ += reading.reclaimed;
  reading.reclaimed = 0;
  if (reclaimed_unanswered_ >= kReclaimNoticed) {
    reading.reclaimed = std::exchange(reclaimed_unanswered_, 0);
    disk_cache_excluded_until_ = now + kDiskCacheExclusion;
  }
  if (disk_cache_excluded_until_ && now < *disk_cache_excluded_until_)
    reading.memory.available = std::min(reading.memory.available, reading.memory.free);
  {
    std::lock_guard lock(latest_mutex_);
    latest_ = reading.memory;
  }

  const auto available = reading.memory.available;
  const auto moved = std::max(available, notified_available_) - std::min(available, notified_available_);
  const bool notify = moved >= kNotifyStep;
  if (notify) notified_available_ = available;

  std::lock_guard lock(subscribers_mutex_);
  for (const auto& subscriber : subscribers_) {
    const auto margin = subscriber.holder == Holder::source_frames ? automatic_source_memory_margin(reading.memory)
                                                                   : automatic_memory_margin(reading.memory);
    const auto bytes = memory_to_release(reading, margin);
    if (!bytes && !notify) continue;
    // What this holder gave counts for the next one.
    const auto given = subscriber.release(bytes);
    reading.memory.available += given;
    reading.memory.free += given;
    reading.reclaimed = reading.reclaimed > given ? reading.reclaimed - given : 0;
  }
}

MemoryWatcher::Subscription MemoryWatcher::subscribe(Holder holder, Release release) {
  std::lock_guard lock(subscribers_mutex_);
  const auto id = ++next_id_;
  const auto position = std::ranges::find_if(subscribers_, [holder](const auto& s) { return s.holder > holder; });
  subscribers_.insert(position, Subscriber{id, holder, std::move(release)});
  return {this, [id](MemoryWatcher* watcher) {
            std::lock_guard held(watcher->subscribers_mutex_);
            std::erase_if(watcher->subscribers_, [id](const auto& s) { return s.id == id; });
          }};
}

}  // namespace vecto::core
