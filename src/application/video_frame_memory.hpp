#pragma once
#include "vecto/core/image_intent.hpp"
#include "vecto/core/page_backed_memory.hpp"
#include <cstddef>
#include <memory>
#include <utility>

namespace vecto::application {
// Decoded video frames: the decoder's 512 MiB residency budget and page-backed
// pixel storage (vecto/core/page_backed_memory.hpp). Frames are large, retained
// by the playback cache and released in bursts from other threads (cache
// eviction, Clear, finished lanes). Each frame is normally mapped on its own and
// unmapped when released: a freed frame never raises the dynamic mmap threshold
// and never stays resident inside a thread's malloc arena (a request can still
// be carved from a free chunk the thread's arena already holds, reusing resident
// memory). Transparent huge pages are kept out of the padding.
// Frame buffers smaller than this keep the ordinary allocation.
inline constexpr std::size_t kPageBackedVideoFrameBytes = core::kPageBackedBytes;
// Released frame storage kept for the next frame of the same size, so transient
// frames (analysis, job and interactive readers) do not map and fault in fresh
// pages for every frame. Bounded; it is not charged to the cache ledger.
inline constexpr std::size_t kVideoFrameReuseCount = 4;
inline constexpr std::size_t kVideoFrameReuseBytes = std::size_t{160} << 20;
// Capacity (in pixels) that `pixels` frame pixels are stored with.
[[nodiscard]] std::size_t video_frame_capacity(std::size_t pixels) noexcept;
// Storage bytes the reuse pool holds now (diagnostic for tests).
[[nodiscard]] std::size_t pooled_video_frame_bytes();
// Reused storage keeps the pixels of its previous frame, so every decode path
// must write every pixel of a frame it returns. Debug builds fill reused storage
// with a pattern no conversion writes (half NaNs) and this asserts that none is
// left; release builds check nothing (clearing costs 1.1 ms per 1440x2560 frame,
// 2.6 ms at 3840x2160: a tenth to a third of the conversion it would guard).
void assert_video_frame_written(const core::ImagePixels&) noexcept;
// The decoded-frame residency budget, sized from the installed RAM.
[[nodiscard]] std::size_t video_frame_budget_bytes();
// Called when the budget is exhausted, once before refusing a frame: gives back retained frames
// nothing is using. Runs on the allocating thread, so it must never wait on a decode.
void set_idle_video_frame_reclaimer(void (*)()) noexcept;
// A frame of `width` x `height` working-space half pixels (none when `external`
// holds the pixels) and its share of the residency budget, released with the
// accounting handle. Throws core::VideoFrameBudgetExhausted when the budget is
// exhausted. Reused storage keeps its previous pixels: the decoder writes every
// pixel of a frame it returns.
[[nodiscard]] std::pair<std::shared_ptr<core::ImagePixels>, std::shared_ptr<void>> allocate_video_frame(
    unsigned width, unsigned height, std::shared_ptr<const core::ExternalImage> external = {});
} // namespace vecto::application
