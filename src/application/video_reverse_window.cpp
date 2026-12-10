#include "video_reverse_window.hpp"
#include "vecto/core/playback_cache.hpp"
extern "C" {
#include <libavutil/frame.h>
}
#include <algorithm>
#include <cstdlib>
#include <iterator>

namespace vecto::application {
namespace {
// A whole 300-frame 1080p 8-bit GOP (about 3.1 MB per frame) fits, so such a
// clip decodes each frame once when tracked backward from its end.
constexpr std::uint64_t kWindowBytes = 1ULL << 30;
// Up to this much may evict cached playback frames; beyond it only free room.
constexpr std::uint64_t kFloorBytes = 64ULL << 20;
constexpr std::size_t kBlockFrames = 16;
std::uint64_t frame_bytes(const AVFrame& frame) {
  std::uint64_t bytes{};
  for (const auto* buffer : frame.buf) if (buffer) bytes += buffer->size;
  for (int i = 0; i < frame.nb_extended_buf; ++i) bytes += frame.extended_buf[i]->size;
  if (!bytes) for (int i = 0; i < AV_NUM_DATA_POINTERS && frame.data[i]; ++i)
    bytes += std::uint64_t(std::abs(frame.linesize[i])) * std::uint64_t(frame.height);
  return std::max<std::uint64_t>(bytes, 1);
}
} // namespace
void VideoReverseWindow::FrameFree::operator()(AVFrame* frame) const noexcept { av_frame_free(&frame); }
VideoReverseWindow::VideoReverseWindow(std::size_t frame_limit) : frame_limit_(frame_limit) {}
VideoReverseWindow::~VideoReverseWindow() = default;
std::optional<VideoReverseWindow::Match> VideoReverseWindow::find(double seconds) {
  // The decoder's rule: the last frame whose time is at or before the request.
  const auto at = seconds + 0.000001;
  if (irregular_ || frames_.empty() || frames_.front().time > at) return {};
  std::size_t i{};
  while (i + 1 < frames_.size() && frames_[i + 1].time <= at) ++i;
  if (i + 1 == frames_.size() && !end_of_stream_) return {}; // successor unknown
  if (frames_.size() > i + 2) { frames_.resize(i + 2); end_of_stream_ = false; release_capacity(); }
  return Match{frames_[i].frame.get(), i + 1 < frames_.size() ? frames_[i + 1].frame.get() : nullptr};
}
void VideoReverseWindow::begin_span() {
  // A new span serves requests before the retained frames: only their first
  // frame (the span's last frame when they are contiguous) can still matter.
  if (frames_.size() > 1) { frames_.resize(1); end_of_stream_ = false; }
  span_.clear(); exhausted_ = false;
  release_capacity();
}
void VideoReverseWindow::push(AVFrame* frame, double time) {
  Entry entry{std::unique_ptr<AVFrame, FrameFree>(frame), time};
  if (!span_.empty() && time <= span_.back().time) irregular_ = true;
  if (!frame_bytes_) frame_bytes_ = frame_bytes(*frame);
  // The retained first frame decoded again ends the span and is dropped by
  // end_span; two span frames (the request and its successor) are always kept.
  const bool again = !frames_.empty() && time == frames_.front().time;
  while (!again && frames_.size() + span_.size() + 1 > std::max(capacity_, frames_.size() + 2) && !grow()) span_.pop_front();
  span_.push_back(std::move(entry));
}
bool VideoReverseWindow::grow() {
  if (exhausted_) return false;
  exhausted_ = true; // until a reservation succeeds
  const auto cap = std::max<std::uint64_t>(2, kWindowBytes / frame_bytes_);
  const auto limit = frame_limit_ ? std::min<std::uint64_t>(frame_limit_, cap) : cap;
  if (capacity_ >= limit) return false;
  const auto frames = std::min<std::uint64_t>(kBlockFrames, limit - capacity_);
  const auto bytes = frames * frame_bytes_;
  auto& cache = core::PlaybackCache::instance();
  if ((capacity_ + frames) * frame_bytes_ > kFloorBytes) {
    const auto memory = cache.metrics();
    if (memory.ram + bytes > memory.ram_limit) return false;
  }
  auto block = cache.reserve(bytes);
  if (!block) return false;
  // Blocks are uniform except a final partial one at the limit, released first.
  blocks_.push_back(std::move(block)); capacity_ += std::size_t(frames);
  exhausted_ = false;
  return true;
}
void VideoReverseWindow::end_span(bool end_of_stream) {
  if (span_.empty()) return;
  if (!end_of_stream && !frames_.empty() && span_.back().time == frames_.front().time &&
      span_.back().frame->best_effort_timestamp == frames_.front().frame->best_effort_timestamp) {
    // The span decoded up to the retained first frame again: they are contiguous.
    span_.pop_back();
    frames_.insert(frames_.begin(), std::make_move_iterator(span_.begin()), std::make_move_iterator(span_.end()));
  } else {
    frames_ = std::move(span_); end_of_stream_ = end_of_stream;
  }
  span_.clear();
  release_capacity();
}
void VideoReverseWindow::release_capacity() {
  // Keep one spare block so a window shrinking by a frame per request does not
  // reserve and release the same block repeatedly.
  const auto used = frames_.size() + span_.size();
  while (!blocks_.empty() && capacity_ >= used + 2 * kBlockFrames) {
    const auto last = capacity_ % kBlockFrames ? capacity_ % kBlockFrames : kBlockFrames;
    blocks_.pop_back(); capacity_ -= last;
  }
  if (blocks_.empty()) capacity_ = 0;
}
} // namespace vecto::application
