#include "video_frame_memory.hpp"
#include "vecto/core/page_backed_memory.hpp"
#include "vecto/core/system_memory.hpp"
#include "vecto/core/video_intent.hpp"
#include <algorithm>
#include <cassert>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace vecto::application {
namespace {
std::atomic<std::size_t> resident_bytes{};
using Storage = std::vector<core::HalfPixel>;
std::size_t storage_bytes(const Storage& storage) noexcept { return storage.capacity() * sizeof(core::HalfPixel); }
// Storage of released frames, oldest first. No heap blocks of its own (a pooled
// object would pin the top of whichever malloc heap it landed in), and never
// destroyed: frames may still be released while the process exits.
struct FramePool final {
  std::mutex mutex;
  std::array<Storage, kVideoFrameReuseCount> frames;
  std::size_t count{}, bytes{};
  Storage take(std::size_t index) noexcept {
    auto storage = std::move(frames[index]);
    std::move(frames.begin() + index + 1, frames.begin() + count, frames.begin() + index);
    --count; bytes -= storage_bytes(storage);
    return storage;
  }
};
FramePool& frame_pool() {
  alignas(FramePool) static std::byte storage[sizeof(FramePool)];
  static auto* pool = new (storage) FramePool;
  return *pool;
}
// Shared-pointer deleter of decoded frames: keeps page-backed storage for the next frame.
void recycle(core::ImagePixels* released) noexcept {
  const std::unique_ptr<core::ImagePixels> frame(released);
  const auto bytes = storage_bytes(frame->half_rgba);
  if (bytes < kPageBackedVideoFrameBytes || bytes > kVideoFrameReuseBytes) return;
  std::array<Storage, kVideoFrameReuseCount> evicted; // released after the lock
  std::size_t evictions{};
  auto& pool = frame_pool();
  const std::lock_guard lock(pool.mutex);
  while (pool.count && (pool.count == kVideoFrameReuseCount || pool.bytes + bytes > kVideoFrameReuseBytes))
    evicted[evictions++] = pool.take(0);
  pool.frames[pool.count++] = std::move(frame->half_rgba); pool.bytes += bytes;
}
std::atomic<void (*)()> idle_frame_reclaimer{};
#ifndef NDEBUG
constexpr core::HalfPixel kUnwritten{0x7fff, 0x7fff, 0x7fff, 0x7fff};
#endif
Storage reuse(std::size_t capacity) {
  auto& pool = frame_pool();
  const std::lock_guard lock(pool.mutex);
  for (auto index = pool.count; index-- > 0;)
    if (pool.frames[index].capacity() == capacity) return pool.take(index);
  return {};
}
} // namespace
std::size_t video_frame_budget_bytes() {
  // One sixteenth of the installed RAM, from a floor that holds a few 4K frames. Every clip
  // retains frames, so a fixed limit refused imports once a few large clips were open.
  constexpr std::uint64_t smallest = 512ULL << 20, largest = 8ULL << 30;
  static const auto budget = static_cast<std::size_t>(std::clamp(core::system_memory().total / 16, smallest, largest));
  return budget;
}
void set_idle_video_frame_reclaimer(void (*reclaim)()) noexcept { idle_frame_reclaimer = reclaim; }
std::size_t video_frame_capacity(std::size_t pixels) noexcept {
  return core::page_backed_capacity(pixels * sizeof(core::HalfPixel)) / sizeof(core::HalfPixel);
}
void assert_video_frame_written([[maybe_unused]] const core::ImagePixels& pixels) noexcept {
  assert(std::ranges::find(pixels.half_rgba, kUnwritten) == pixels.half_rgba.end());
}
std::size_t pooled_video_frame_bytes() {
  auto& pool = frame_pool();
  std::lock_guard lock(pool.mutex);
  return pool.bytes;
}
std::pair<std::shared_ptr<core::ImagePixels>, std::shared_ptr<void>> allocate_video_frame(unsigned width, unsigned height,
    std::shared_ptr<const core::ExternalImage> external) {
  const auto count = std::size_t(width) * height;
  const auto bytes = external ? external->byte_size() : count * sizeof(core::HalfPixel);
  const auto budget = video_frame_budget_bytes();
  if (resident_bytes.fetch_add(bytes) + bytes > budget) {
    resident_bytes.fetch_sub(bytes);
    // Retained previews are what a montage fills this with: give them back before refusing.
    if (const auto reclaim = idle_frame_reclaimer.load()) reclaim();
    if (resident_bytes.fetch_add(bytes) + bytes > budget) {
      resident_bytes.fetch_sub(bytes);
      throw core::VideoFrameBudgetExhausted("Video frame cache limit (" + std::to_string(budget >> 20) + " MiB) reached");
    }
  }
  std::shared_ptr<void> accounting(nullptr, [bytes](void*) { resident_bytes.fetch_sub(bytes); });
  std::shared_ptr<core::ImagePixels> pixels;
  if (external) {
    pixels = std::make_shared<core::ImagePixels>();
    pixels->external = std::move(external);
  } else {
    const auto capacity = video_frame_capacity(count);
    auto frame = std::make_unique<core::ImagePixels>();
    if (capacity * sizeof(core::HalfPixel) >= kPageBackedVideoFrameBytes) frame->half_rgba = reuse(capacity);
    [[maybe_unused]] const bool reused = frame->half_rgba.capacity() == capacity;
    if (!reused) {
      frame->half_rgba.reserve(capacity);
      if (capacity > count)
        core::keep_padding_small(frame->half_rgba.data(), count * sizeof(core::HalfPixel), capacity * sizeof(core::HalfPixel));
    }
    frame->half_rgba.resize(count);
#ifndef NDEBUG
    if (reused) std::ranges::fill(frame->half_rgba, kUnwritten);
#endif
    pixels = std::shared_ptr<core::ImagePixels>(frame.release(), recycle);
  }
  pixels->width = pixels->source_width = width; pixels->height = pixels->source_height = height;
  pixels->interpretation = "Video · sRGB / BT.709";
  return {std::move(pixels), std::move(accounting)};
}
} // namespace vecto::application
