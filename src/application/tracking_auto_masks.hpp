#pragma once
// Auto Masks of a Motion Tracker (motion-tracking.md 9): moving subjects and the sky found per
// analysed frame and excluded from the tracker's analysis like an Exclude mask entry.
//
// Subjects: the D-FINE S detector (COCO) finds people, animals and vehicles every few frames; each
// box is segmented by SAM 2.1 Small (matte_segmentation.hpp, box prompt) and the union is dilated a
// little. Sky: the U2-Net sky model at low resolution. Both models run in-process on the CPU through
// the same ONNX Runtime as SAM (no GPU inference library enters the Vecto process). A detection
// frame's mask is reused for the next frames of its interval (the walker moves a few pixels, the
// dilation covers it), and kept in a bounded cache keyed by the footage's content identity, the mode
// and the installed models, so Camera Track and Dense Point Cloud of one shot share it.
#include "vecto/core/tracking_masks.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
struct ImagePixels;
struct TrackingSourceIdentity;

// The installed models: `runtime` is the ONNX Runtime library, `folder` holds detector.onnx and
// sky.onnx. Empty paths: not installed. Thread-safe; a change renews cached masks.
void configure_tracking_auto_mask_models(std::filesystem::path runtime, std::filesystem::path folder);
// Why `mode` cannot run (a model is missing or failed to load), or empty when it can.
[[nodiscard]] std::string tracking_auto_masks_unavailable(TrackingAutoMasks mode);

// The cache identity of a tracker's footage: its content digest, interpretation and stream.
[[nodiscard]] std::string tracking_auto_mask_footage(const TrackingSourceIdentity&);

// Masks are computed at this longer side; a detection serves this many frames.
inline constexpr std::uint32_t kAutoMaskSide = 640;
inline constexpr int kAutoMaskInterval = 6;

// One detection frame's mask, 255 where masked (row-major width x height).
struct AutoMaskImage final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> masked;
  std::size_t subjects{};  // segmented detections
  bool sky{};              // whether any sky was found
  [[nodiscard]] std::size_t byte_size() const noexcept { return masked.size() + sizeof(AutoMaskImage); }
};

// Merges `mask` into an analysis mask of the same frame: its masked pixels become unusable and
// analysis-masked (box and coverage index rebuilt).
void merge_auto_mask(AnalysisMask& analysis, const AutoMaskImage& mask);

// A run's producer. Thread-safe; mask() blocks while the models run.
class TrackingAutoMaskProducer final {
 public:
  // Null for Off. `footage`: the source's content identity (digest and interpretation).
  [[nodiscard]] static std::shared_ptr<TrackingAutoMaskProducer> make(TrackingAutoMasks mode, const std::string& footage);
  TrackingAutoMaskProducer(TrackingAutoMasks mode, std::uint64_t key) : mode_(mode), key_(key) {}

  // The frame's mask: a cached detection of this footage within the interval before it, or a new one.
  // Throws std::runtime_error when the models are missing or fail.
  [[nodiscard]] std::shared_ptr<const AutoMaskImage> mask(const ImagePixels& frame);
  // The frame's mask resampled to width x height (255 masked); empty when nothing is masked.
  [[nodiscard]] std::vector<std::uint8_t> mask_at(const ImagePixels& frame, std::uint32_t width, std::uint32_t height);

  [[nodiscard]] TrackingAutoMasks mode() const noexcept { return mode_; }
  [[nodiscard]] std::size_t detections() const noexcept { return detections_.load(); }
  [[nodiscard]] double seconds() const noexcept { return double(nanoseconds_.load()) * 1e-9; }

 private:
  TrackingAutoMasks mode_;
  std::uint64_t key_;
  std::atomic<std::size_t> detections_{};
  std::atomic<std::int64_t> nanoseconds_{};
};
} // namespace vecto::core
