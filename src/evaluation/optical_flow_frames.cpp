#include "optical_flow_frames.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <vector>
namespace vecto::core {
namespace {
constexpr std::size_t kLanes = 4;                         // parallel decoders
constexpr std::size_t kLaneBytes = std::size_t(32) << 20; // buffered luma per lane
// The preview path's luma: square root of linear Rec. 709 luminance, 8 bits.
std::shared_ptr<const OpticalFlowLuma> converted_luma(const ImagePixels& pixels) {
  auto luma = std::make_shared<OpticalFlowLuma>(OpticalFlowLuma{pixels.width, pixels.height, {}});
  luma->bytes.resize(pixels.half_rgba.size());
  for (std::size_t i = 0; i < luma->bytes.size(); ++i) {
    const auto pixel = image_pixel(pixels, i);
    const double value = std::clamp(.2126 * pixel[0] + .7152 * pixel[1] + .0722 * pixel[2], 0., 1.);
    luma->bytes[i] = std::uint8_t(std::lround(255 * std::sqrt(value)));
  }
  return luma;
}
// Box taps of one output sample: the source samples covering [index, index + 1) /
// scale with their overlap weights.
struct Taps final { std::uint32_t first{}; std::vector<float> weights; };
std::vector<Taps> area_taps(std::uint32_t source, std::uint32_t target) {
  std::vector<Taps> taps(target);
  const double step = double(source) / target;
  for (std::uint32_t i = 0; i < target; ++i) {
    const double begin = i * step, end = std::min(double(source), (i + 1) * step);
    taps[i].first = std::uint32_t(begin);
    for (auto s = taps[i].first; double(s) < end; ++s)
      taps[i].weights.push_back(float((std::min(end, s + 1.) - std::max(begin, double(s))) / step));
  }
  return taps;
}
// Area-averaged luma at `max_side` on the longer side (the preview readers' size).
std::shared_ptr<const OpticalFlowLuma> fit_luma(const OpticalFlowCarriedLuma& source, unsigned max_side) {
  const auto longest = std::max(source.width, source.height);
  if (longest <= max_side)
    return std::make_shared<OpticalFlowLuma>(OpticalFlowLuma{source.width, source.height,
        std::vector<std::uint8_t>(source.bytes, source.bytes + std::size_t(source.width) * source.height)});
  const double scale = double(max_side) / longest;
  const auto width = std::max(1U, std::uint32_t(std::lround(source.width * scale)));
  const auto height = std::max(1U, std::uint32_t(std::lround(source.height * scale)));
  thread_local std::uint32_t taps_source_width{}, taps_source_height{}, taps_width{}, taps_height{};
  thread_local std::vector<Taps> columns, rows;
  if (taps_source_width != source.width || taps_width != width) { columns = area_taps(source.width, width); taps_source_width = source.width; taps_width = width; }
  if (taps_source_height != source.height || taps_height != height) { rows = area_taps(source.height, height); taps_source_height = source.height; taps_height = height; }
  auto result = std::make_shared<OpticalFlowLuma>(OpticalFlowLuma{width, height, std::vector<std::uint8_t>(std::size_t(width) * height)});
  const auto& column_taps = columns; const auto& row_taps = rows;
  parallel_work(height, std::size_t(source.width) * source.height * 2, [&](std::size_t y) {
    thread_local std::vector<float> line;
    line.assign(width, 0.F);
    const auto& row = row_taps[y];
    for (std::size_t k = 0; k < row.weights.size(); ++k) {
      const auto* in = source.bytes + std::size_t(row.first + k) * source.width;
      const float weight = row.weights[k];
      for (std::uint32_t x = 0; x < width; ++x) {
        const auto& column = column_taps[x];
        float sum{};
        for (std::size_t j = 0; j < column.weights.size(); ++j) sum += column.weights[j] * float(in[column.first + j]);
        line[x] += weight * sum;
      }
    }
    auto* out = result->bytes.data() + y * width;
    for (std::uint32_t x = 0; x < width; ++x) out[x] = std::uint8_t(std::lround(std::clamp(line[x], 0.F, 255.F)));
  });
  return result;
}
OpticalFlowCarriedLuma carried_luma(const ImagePixels& pixels) {
  auto luma = optical_flow_carried_luma(pixels);
  return luma.bytes && luma.width == pixels.width && luma.height == pixels.height ? luma : OpticalFlowCarriedLuma{};
}
} // namespace
OpticalFlowFrameQueue::OpticalFlowFrameQueue(std::weak_ptr<VideoFrameSource> source, double source_in, double source_out,
    unsigned max_side)
    : source_(std::move(source)), in_(source_in), out_(source_out), max_side_(max_side) {
  lanes_.reserve(kLanes - 1);
  first_ = std::thread([this] { first_lane(); });
}
OpticalFlowFrameQueue::~OpticalFlowFrameQueue() {
  stop();
  first_.join(); // only the first lane adds extra lanes
  for (auto& lane : lanes_) lane.join();
}
void OpticalFlowFrameQueue::stop() {
  stop_.request_stop();
  std::lock_guard lock(mutex_);
  changed_.notify_all();
}
std::optional<OpticalFlowFrame> OpticalFlowFrameQueue::next() {
  std::unique_lock lock(mutex_);
  for (;;) {
    if (error_) std::rethrow_exception(error_);
    if (stop_.stop_requested()) return std::nullopt;
    if (planned_) {
      while (current_ < segments_.size() && segments_[current_].done && segments_[current_].frames.empty()) {
        ++current_;
        changed_.notify_all();
      }
      if (current_ >= segments_.size()) return std::nullopt;
      auto& segment = segments_[current_];
      if (!segment.frames.empty()) {
        auto frame = std::move(segment.frames.front());
        segment.frames.pop_front();
        changed_.notify_all();
        return frame;
      }
    } else if (ended_) return std::nullopt;
    changed_.wait(lock);
  }
}
std::shared_ptr<VideoFrameReader> OpticalFlowFrameQueue::open(bool analysis, bool retry) {
  // The registry holds the source weakly; readers own their decoders. A preview
  // decoder may be refused while the shared reader budget is exhausted; retry briefly.
  std::shared_ptr<VideoFrameReader> reader;
  for (int attempt = 0; !reader && attempt < (analysis || !retry ? 1 : 50) && !stop_.stop_requested(); ++attempt) {
    const auto source = source_.lock();
    if (!source) break;
    reader = analysis ? source->make_analysis_reader(stop_.get_token()) : source->make_preview_reader(stop_.get_token(), max_side_);
    if (!reader && !analysis && retry) std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  return reader;
}
void OpticalFlowFrameQueue::fail() {
  std::lock_guard lock(mutex_);
  if (!error_) error_ = std::current_exception();
  changed_.notify_all();
}
std::optional<std::size_t> OpticalFlowFrameQueue::claim() {
  // A lane takes the next segment once it is within the buffered window.
  std::unique_lock lock(mutex_);
  for (;;) {
    if (stop_.stop_requested() || error_) return std::nullopt;
    const auto next = std::ranges::find_if(segments_, [](const Segment& segment) { return !segment.claimed; });
    if (next == segments_.end()) return std::nullopt;
    const auto index = std::size_t(next - segments_.begin());
    if (index < current_ + kLanes) { next->claimed = true; return index; }
    changed_.wait(lock);
  }
}
void OpticalFlowFrameQueue::push(std::size_t segment, OpticalFlowFrame frame) {
  std::unique_lock lock(mutex_);
  changed_.wait(lock, [&] { return segments_[segment].frames.size() < capacity_ || stop_.stop_requested(); });
  segments_[segment].frames.push_back(std::move(frame));
  changed_.notify_all();
}
void OpticalFlowFrameQueue::decode(VideoFrameReader& reader, std::size_t index, double time) {
  const double begin = segments_[index].begin, end = segments_[index].end;
  while (!stop_.stop_requested() && time < out_) {
    const auto pixels = reader.frame(time);
    if (!pixels || !(pixels->frame_end > pixels->frame_begin) || pixels->frame_end <= time) break; // the source's end
    if (pixels->frame_begin >= end) break;
    time = pixels->frame_end;
    // The frame covering a later segment's start belongs to the segment before it.
    if (index > 0 && pixels->frame_begin < begin) continue;
    OpticalFlowFrame frame{pixels->frame_begin, pixels->frame_end, nullptr};
    if (carried_) {
      const auto luma = carried_luma(*pixels);
      if (!luma.bytes) throw std::runtime_error("Optical flow analysis frame without decoder luma");
      frame.luma = fit_luma(luma, max_side_);
    } else {
      if (pixels->half_rgba.empty()) break;
      frame.luma = converted_luma(*pixels);
    }
    push(index, std::move(frame));
  }
  std::lock_guard lock(mutex_);
  segments_[index].done = true;
  changed_.notify_all();
}
void OpticalFlowFrameQueue::first_lane() {
  try {
    // The first frame selects the decoder path and sizes the segments.
    auto reader = open(true, false);
    bool carried = bool(reader);
    OpticalFlowFrame first;
    while (!stop_.stop_requested()) {
      if (!reader) {
        reader = open(false, true);
        if (!reader) {
          if (stop_.stop_requested() || source_.expired()) break;
          throw std::runtime_error("No decoder is available for optical flow analysis; close other video work and retry");
        }
      }
      const auto pixels = reader->frame(in_);
      if (!pixels || !(pixels->frame_end > pixels->frame_begin)) break;
      if (carried) {
        const auto luma = carried_luma(*pixels);
        if (!luma.bytes) { carried = false; reader.reset(); continue; }
        first.luma = fit_luma(luma, max_side_);
      } else if (!pixels->half_rgba.empty()) first.luma = converted_luma(*pixels);
      else break;
      first.begin = pixels->frame_begin; first.end = pixels->frame_end;
      break;
    }
    if (!first.luma) {
      std::lock_guard lock(mutex_);
      ended_ = true;
      changed_.notify_all();
      return;
    }
    // Segments hold at most one lane's buffered frames, so a segment that is waiting
    // for the estimation never stalls on a full buffer.
    const auto capacity = std::clamp<std::size_t>(kLaneBytes / std::max<std::size_t>(1, first.luma->bytes.size()), 32, 1024);
    // Short ranges still give every lane a segment (each segment start costs a seek).
    const double length = std::min(std::max(first.end - first.begin, 1e-3) * double(capacity),
                                   std::max(1., (out_ - in_) / double(kLanes)));
    std::vector<Segment> segments;
    for (double begin = in_; begin < out_; begin += length) segments.push_back({begin, std::min(out_, begin + length), {}, false, false});
    const double resume = first.end;
    {
      std::lock_guard lock(mutex_);
      segments_ = std::move(segments);
      capacity_ = capacity; carried_ = carried;
      segments_.front().claimed = true;
      segments_.front().frames.push_back(std::move(first));
      planned_ = true;
      for (std::size_t i = 1; i < std::min(kLanes, segments_.size()); ++i) lanes_.emplace_back([this] { extra_lane(); });
      changed_.notify_all();
    }
    decode(*reader, 0, resume);
    while (const auto index = claim()) decode(*reader, *index, segments_[*index].begin);
  } catch (...) {
    fail();
  }
  std::lock_guard lock(mutex_);
  ended_ = true;
  changed_.notify_all();
}
void OpticalFlowFrameQueue::extra_lane() {
  try {
    // A lane that gets no decoder leaves its segments to the others.
    const auto reader = open(carried_, false);
    if (!reader) return;
    while (const auto index = claim()) decode(*reader, *index, segments_[*index].begin);
  } catch (...) {
    fail();
  }
}
} // namespace vecto::core
