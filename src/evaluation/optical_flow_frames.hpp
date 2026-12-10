#pragma once
#include "vecto/core/optical_flow_estimation.hpp"
#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>
namespace vecto::core {
class VideoFrameSource;
class VideoFrameReader;
// One analysis frame: its source PTS interval and luma at the analysis size.
struct OpticalFlowFrame final {
  double begin{}, end{};
  std::shared_ptr<const OpticalFlowLuma> luma;
};
// Decodes the analyzed source range ahead of the estimation and delivers its frames in
// order. Frames come from the exact analysis decoder's own luma (no working-space
// image), area-averaged to `max_side`; sources without it (HDR, wide gamut, rotated,
// image sequences) use the converted preview frames. The range is split into segments
// that up to four lanes, each with its own decoder, decode in parallel; buffered frames
// stay within a fixed memory bound.
class OpticalFlowFrameQueue final {
 public:
  OpticalFlowFrameQueue(std::weak_ptr<VideoFrameSource> source, double source_in, double source_out, unsigned max_side);
  ~OpticalFlowFrameQueue();
  OpticalFlowFrameQueue(const OpticalFlowFrameQueue&) = delete;
  OpticalFlowFrameQueue& operator=(const OpticalFlowFrameQueue&) = delete;
  // The next frame; nullopt at the end of the range or after stop(). Rethrows a
  // decoding failure.
  [[nodiscard]] std::optional<OpticalFlowFrame> next();
  void stop();
 private:
  struct Segment final {
    double begin{}, end{}; // frames whose PTS begins in [begin, end)
    std::deque<OpticalFlowFrame> frames;
    bool claimed{}, done{};
  };
  void first_lane();
  void extra_lane();
  [[nodiscard]] std::shared_ptr<VideoFrameReader> open(bool analysis, bool retry);
  [[nodiscard]] std::optional<std::size_t> claim();
  void decode(VideoFrameReader&, std::size_t segment, double time);
  void push(std::size_t segment, OpticalFlowFrame);
  void fail();
  std::weak_ptr<VideoFrameSource> source_;
  double in_{}, out_{};
  unsigned max_side_{};
  std::stop_source stop_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<Segment> segments_; // planned once from the first frame, then fixed
  std::size_t current_{}, capacity_{};
  bool planned_{}, ended_{}, carried_{};
  std::exception_ptr error_;
  std::vector<std::thread> lanes_; // only first_lane() mutates; read after first_ joins
  std::thread first_; // joined, followed by extra lanes, before state is destroyed
};
} // namespace vecto::core
