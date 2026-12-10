#pragma once
#include "vecto/core/recording_cleanup.hpp"
#include "vecto/core/recording_input.hpp"
#include "vecto/core/document_primitives.hpp"
#include <memory>

namespace vecto::core {
struct RecordingMotionPoint final {
  RecordingInput input;
  Point clean; // Physical desktop pixels in input's immutable mapping.
  bool anchor{}, break_before{}, boundary_only{};
};
struct RecordingMotion final {
  std::vector<RecordingMotionPoint> points;
  std::string error;
  [[nodiscard]] std::optional<RecordingMotionPoint> at(double seconds) const;
};
// One-second evaluation tiles, bounded halos and one retained tile per consumer.
// Source object identity represents immutable take identity/digest/revision.
// Interactive and final evaluation use the same time-weighted algorithm.
class RecordingMotionCache final {
 public:
  std::shared_ptr<const RecordingMotion> evaluate(std::shared_ptr<const RecordingInputSource>,
      const RecordingCleanup&, double seconds, double clip_first, double clip_last);
 private:
  std::shared_ptr<const RecordingInputSource> source_;
  RecordingCleanup cleanup_;
  double tile_{-1}, first_{}, last_{};
  std::shared_ptr<const RecordingMotion> result_;
};
[[nodiscard]] bool recording_same_mapping(const RecordingInput&, const RecordingInput&);
[[nodiscard]] Point recording_video_point(const RecordingInput&, Point desktop, double width, double height);
} // namespace vecto::core
