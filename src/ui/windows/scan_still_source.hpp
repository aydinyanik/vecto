#pragma once
// Stream from Disk stills (scanned drawings, docs/features/painting-and-animation.md
// Stage 12a): each linked scan is decoded on demand into one shared cache bounded to
// kScanCacheBytes, least recently shown first out. Interactive requests queue a
// background decode (newest first) and report the frame pending; waiting requests
// (output, playback caching) decode at once.
#include "vecto/core/image_intent.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>

namespace vecto::ui::windows {

inline constexpr std::size_t kScanCacheBytes = 1ULL << 30;

// A source for a streamed Image; the file's size and time are captured now, and a
// later change is reported (error()) instead of decoding different pixels.
[[nodiscard]] std::shared_ptr<core::VideoFrameSource> open_scan_still(const core::ImageIntent&);

// Import preparation (worker thread): reads and digests one scan, decodes it once for
// its pixel size and keeps that decode in the shared cache. The result is a streamed
// Image intent sized in pixels, with its source attached.
[[nodiscard]] core::ImageIntent prepare_scan_still(const std::filesystem::path&, std::stop_token = {});

// The shared decoded bytes (tests and diagnostics).
[[nodiscard]] std::size_t scan_cache_bytes() noexcept;

}  // namespace vecto::ui::windows
