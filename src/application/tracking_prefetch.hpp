#pragma once
#include "vecto/core/video_intent.hpp"
#include <memory>
#include <stop_token>
#include <vector>
namespace vecto::core {
// Decode-ahead for an exact analysis reader. Once requests advance sequentially
// (each one is the previous frame's end, or half a time-base tick before its
// start when tracking backward), one worker holding a CPU lease decodes the
// following frames in that order into a bounded ring while the caller analyses
// the current frame. Any other request (the start, a jump) waits for the worker
// to go idle and decodes synchronously, so every result is the frame the reader
// itself returns. Without a CPU lease the reader is returned as is.
[[nodiscard]] std::shared_ptr<VideoFrameReader> prefetch_analysis_frames(std::shared_ptr<VideoFrameReader>, std::stop_token);

// Decode-ahead for a known list of requests (a calibration scan's sampled frames, TRACK-004 T4b fix):
// one worker holding a CPU lease decodes `times` in order through the reader (which seeks or decodes
// forward as it does for any jump) into a ring of at most `max_slots` frames and `ring_bytes`, reserved
// once from the shared RAM ledger, while the caller analyses earlier frames. next() returns the frames
// in order and null after the last; it rethrows a decode error. Without a CPU lease or a reservation
// every frame decodes on the caller's thread when it is asked for.
class ScheduledFrames {
 public:
  virtual ~ScheduledFrames() = default;
  [[nodiscard]] virtual std::shared_ptr<const ImagePixels> next() = 0;
  // Bytes reserved for frames decoded ahead (0 while none are, or without decode-ahead).
  [[nodiscard]] virtual std::uint64_t ring_bytes() const = 0;
};
[[nodiscard]] std::unique_ptr<ScheduledFrames> schedule_analysis_frames(std::shared_ptr<VideoFrameReader>, std::vector<double> times,
                                                                       std::stop_token, std::uint64_t ring_bytes, std::size_t max_slots);
} // namespace vecto::core
