#pragma once
#include "vecto/core/image_intent.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace vecto::application {
// One decoded frame and the source time span it shows.
struct VideoFrameSample final {
  double begin{}, end{};
  std::shared_ptr<const core::ImagePixels> pixels;
  // Decoder residency has its own budget. Once evicted here, any immutable
  // image retained by timeline scenes belongs to the playback cache's ledger.
  std::shared_ptr<void> accounting;
  // Use the decoder's timestamp tolerance on both ends of the half-open range.
  // Otherwise a frame selected just before its PTS never satisfies the cache.
  bool contains(double time) const { return time + 0.000001 >= begin && time + 0.000001 < end; }
};
// Retains the last four exact samples of one ordered decode lane: a retime pair
// plus the previous/next frames temporal FX history (Video Denoise) reads around
// it; eviction would force a re-decode, new pixels and a GPU re-upload per frame.
// Earlier samples are only remembered weakly, so a wider temporal window
// (Deflicker's 17 frames, Temporal Shift's shared 512-request capture budget)
// finds the frames its scenes and effect caches still hold without retaining any.
// A forgotten frame decodes into a second copy of the same pixels, which every
// holder then keeps and uploads separately. A miss before the codec's position
// also restarts it at the preceding keyframe: with a long GOP, every frame up to
// the request again.
class VideoFrameMemo final {
 public:
  [[nodiscard]] std::shared_ptr<const core::ImagePixels> find(double time);
  std::shared_ptr<const core::ImagePixels> store(VideoFrameSample sample);
 private:
  struct Slot final { VideoFrameSample sample; std::uint64_t used{}; };
  struct Seen final { VideoFrameSample span; std::weak_ptr<const core::ImagePixels> pixels; };
  std::array<Slot, 4> slots_{};
  std::array<Seen, 512> seen_{};
  std::size_t next_seen_{};
  std::uint64_t use_{};
};
} // namespace vecto::application
