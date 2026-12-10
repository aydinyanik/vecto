#pragma once
#include "vecto/geometry/image_trace.hpp"
#include "vecto/core/playback_cache.hpp"

#include <list>
#include <mutex>

namespace vecto::core {
struct ImageTraceEvaluationCache final {
  struct Entry final {
    std::weak_ptr<const ImagePixels> pixels;
    ImageTraceIntent settings;
    std::shared_ptr<const geometry::ImageTraceResult> trace;
    std::shared_ptr<void> accounting;
  };
  std::shared_ptr<const geometry::ImageTraceResult> find(
      const std::shared_ptr<const ImagePixels>& pixels, const ImageTraceIntent& settings) {
    std::lock_guard lock(mutex);
    for (auto it = entries.begin(); it != entries.end(); ++it)
      if (it->pixels.lock() == pixels && it->settings == settings) {
        auto result = it->trace;
        entries.splice(entries.begin(), entries, it);
        return result;
      }
    return {};
  }
  void retain(const std::shared_ptr<const ImagePixels>& pixels, const ImageTraceIntent& settings,
              std::shared_ptr<const geometry::ImageTraceResult> trace) {
    constexpr std::uint64_t budget = 128ULL << 20;
    if (trace->bytes > budget) return;
    std::lock_guard lock(mutex);
    while (!entries.empty() && (entries.size() >= 8 || bytes+trace->bytes > budget)) {
      bytes -= entries.back().trace->bytes; entries.pop_back();
    }
    auto accounting = PlaybackCache::instance().reserve(trace->bytes, false);
    if (!accounting && trace->bytes) return;
    bytes += trace->bytes;
    entries.push_front({pixels, settings, std::move(trace), std::move(accounting)});
  }
  std::mutex mutex;
  std::list<Entry> entries;
  std::uint64_t bytes{};
};
} // namespace vecto::core
