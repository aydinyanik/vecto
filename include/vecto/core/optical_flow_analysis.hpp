#pragma once
// Runtime background analysis behind the Optical Flow Field. Never authored or
// serialized: grids are derived from a video source and disposable.
#include "vecto/core/optical_flow_estimation.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>
namespace vecto::core {
class VideoFrameSource;
struct ImageIntent;
struct FieldIntent;
class Document;
struct OpticalFlowAnalysisSettings;
struct OpticalFlowAnalysisKey final {
  OpticalFlowEstimateSettings estimate;
  std::uint32_t max_side{512}; // analysis grid's longer side
  double source_in{}, source_out{}; // analyzed source seconds [in, out)
  // Accumulated movement since the reference frame (index of the analyzed sample) is
  // added to every grid. Per Frame-only analyses skip it.
  bool accumulated{};
  std::uint32_t reference_frame{};
  std::uint32_t drift_interval{}; // 0: no drift correction
  // Media identity (content digest) naming the disk cache; empty disables it. Not part
  // of equality: the registry already keys analyses by their source.
  std::string media;
  friend bool operator==(const OpticalFlowAnalysisKey& a, const OpticalFlowAnalysisKey& b) {
    return a.estimate.quality == b.estimate.quality && a.estimate.smoothness == b.estimate.smoothness &&
        a.max_side == b.max_side && a.source_in == b.source_in && a.source_out == b.source_out &&
        a.accumulated == b.accumulated &&
        (!a.accumulated || (a.reference_frame == b.reference_frame && a.drift_interval == b.drift_interval));
  }
};
// Grid parts a consumer reads (bit flags); a decoded grid may leave the others empty.
inline constexpr std::uint8_t kOpticalFlowMotion = 1, kOpticalFlowForward = 2, kOpticalFlowInverse = 4,
    kOpticalFlowAllParts = 7;
// One analyzed source sample. Cell (x, y) covers the oriented frame area
// [x, x + 1) x [y, y + 1) of a width x height grid spanning the whole image.
struct OpticalFlowGrid final {
  std::uint32_t width{}, height{};
  // Movement of the content now at each cell since the previous source frame,
  // in grid cells per source frame: (dx, dy) per cell.
  std::vector<float> motion;
  std::vector<std::uint8_t> confidence; // forward/backward consistency, 0-255
  std::array<float, 2> translation{};   // dominant (camera) translation, cells/frame
  // Dominant similarity motion: displacement at (x, y) is
  // (s0*X - s1*Y + s2, s1*X + s0*Y + s3) with X = x - s4, Y = y - s5.
  std::array<float, 6> similarity{};
  double source_frame_seconds{}; // duration of one source frame
  bool cut{}; // scene cut: no correspondence with the previous sample
  // Accumulated analyses only (empty otherwise), in grid cells since the reference
  // frame. forward is indexed at reference positions, inverse at current positions.
  bool accumulated{};
  std::vector<float> forward, inverse;
  std::vector<std::uint8_t> forward_confidence, inverse_confidence; // trajectory confidence, 0-255
  std::array<float, 2> accumulated_translation{}; // dominant accumulated movement
  std::array<float, 6> accumulated_similarity{};  // same convention as similarity
  [[nodiscard]] bool has_accumulated() const noexcept { return accumulated; }
};
struct OpticalFlowStatus final {
  std::size_t analyzed{}, total{}; // total is an estimate until complete
  bool complete{};
  std::string error;
};
class OpticalFlowAnalysis {
 public:
  virtual ~OpticalFlowAnalysis() = default;
  // The grid of the source sample covering `seconds`; null until analyzed. With
  // `wait`, blocks until that sample is analyzed, the analysis ends or the caller's
  // `stop` is requested (the analysis keeps running for its other clients). Only
  // `parts` (kOpticalFlow* flags) are decoded; the others may be empty.
  [[nodiscard]] virtual std::shared_ptr<const OpticalFlowGrid> grid(double seconds, bool wait,
      std::uint8_t parts = kOpticalFlowAllParts, std::stop_token stop = {}) const = 0;
  [[nodiscard]] virtual OpticalFlowStatus status() const = 0;
  [[nodiscard]] virtual std::size_t stored_bytes() const noexcept = 0;
};
// The analysis key of a placed video's used source range.
[[nodiscard]] OpticalFlowAnalysisKey optical_flow_analysis_key(const ImageIntent&, const OpticalFlowAnalysisSettings&,
    bool accumulated = false);
// True when the Field needs accumulated movement: Accumulated Mode, or a keyed Mode
// (one accumulated analysis then serves both modes).
[[nodiscard]] bool optical_flow_needs_accumulation(const Document&, const FieldIntent&);
// The shared analysis of `source` for `key`, started on first request and kept in
// a bounded registry. Null without an installed estimator or analysis frames.
[[nodiscard]] std::shared_ptr<const OpticalFlowAnalysis> request_optical_flow_analysis(
    const std::shared_ptr<VideoFrameSource>& source, const OpticalFlowAnalysisKey& key);
// Advances whenever any analysis publishes grids or ends; UIs poll it to re-evaluate
// frames that waited for analysis.
[[nodiscard]] std::uint64_t optical_flow_analysis_revision() noexcept;
} // namespace vecto::core
