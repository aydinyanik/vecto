#include "video_frame_memo.hpp"
#include <algorithm>
#include <utility>

namespace vecto::application {
std::shared_ptr<const core::ImagePixels> VideoFrameMemo::find(double time) {
  for (auto& slot : slots_) if (slot.sample.pixels && slot.sample.contains(time)) { slot.used = ++use_; return slot.sample.pixels; }
  for (const auto& seen : seen_) if (seen.span.contains(time)) if (auto pixels = seen.pixels.lock()) return pixels;
  return {};
}
std::shared_ptr<const core::ImagePixels> VideoFrameMemo::store(VideoFrameSample sample) {
  seen_[next_seen_] = {{sample.begin, sample.end, {}, {}}, sample.pixels};
  next_seen_ = (next_seen_ + 1) % seen_.size();
  auto& slot = *std::ranges::min_element(slots_, {}, &Slot::used);
  slot = {std::move(sample), ++use_};
  return slot.sample.pixels;
}
} // namespace vecto::application
