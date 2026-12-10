#pragma once
// Runtime background analysis behind the Depth (AI) Field. Never authored or serialized:
// depth frames are derived from an image or video and disposable.
#include "vecto/core/depth_ai_field.hpp"
#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
namespace vecto::core {
class VideoFrameSource;
struct ImageIntent;
struct ImagePixels;

// The model's fixed input. Other shapes are fitted inside it, so a frame's depth can
// be smaller than this on one axis.
inline constexpr std::size_t kDepthAiInputWidth = 910, kDepthAiInputHeight = 518;

// A timeline time can land a hair before the timestamp of the frame it means: on a 30 fps clip,
// frame 14 maps to 0.4666666666666666 against a timestamp of 0.4666666666666667. Frame lookups use
// this time, or depth comes from the previous frame on about one frame in ten.
[[nodiscard]] constexpr double depth_ai_lookup_time(double seconds) noexcept {
  return seconds + 1e-6;
}

// The form of a depth frame's pixels.
//   relative: 0-1 across the whole analysis, 1 nearest. What the Field samples.
//   distance: camera distance, for Depth of Field. The model only knows relative depth, so
//             this spreads it from kDepthAiNearDistance to kDepthAiFarDistance.
enum class DepthAiValues : std::uint8_t { relative, distance };
inline constexpr float kDepthAiNearDistance = 1.F, kDepthAiFarDistance = 100.F;

struct DepthAiAnalysisKey final {
  std::string model;
  double source_in{}, source_out{}; // analyzed source seconds [in, out); both 0 for a still
  std::string media;                // content digest: names the disk cache and identifies stills
  friend bool operator==(const DepthAiAnalysisKey&, const DepthAiAnalysisKey&) = default;
};

struct DepthAiStatus final {
  std::size_t analyzed{}, total{}; // total is an estimate until complete
  bool complete{};
  std::string error;
  std::string device; // "GPU" or "CPU" while the model runs; empty otherwise
  std::string waiting; // What the job waits for before it can start; empty otherwise
};

class DepthAiAnalysis {
 public:
  virtual ~DepthAiAnalysis() = default;
  // The depth of the source sample covering `seconds` as opaque grey pixels. Null until
  // analyzed. With `wait`, blocks until that sample is analyzed, the analysis ends or
  // the caller's `stop` is requested (the analysis keeps running for its other clients).
  [[nodiscard]] virtual std::shared_ptr<const ImagePixels> pixels(double seconds, bool wait,
                                                                  DepthAiValues values = DepthAiValues::relative,
                                                                  std::stop_token stop = {}) const = 0;
  [[nodiscard]] virtual DepthAiStatus status() const = 0;
  [[nodiscard]] virtual std::size_t stored_bytes() const noexcept = 0;
};

// One running model job. Frames go in as RGB8 at the model's input size, and depth comes
// out in the same order. All calls may block and throw on failure.
class DepthAiEstimator {
 public:
  virtual ~DepthAiEstimator() = default;
  virtual void push(std::span<const std::uint8_t> rgb) = 0;
  virtual void finish() = 0;
  // Reads the next depth frame. False once every frame has been delivered.
  [[nodiscard]] virtual bool next(std::span<float> depth) = 0;
  [[nodiscard]] virtual std::string device() const = 0;
  // Ends the job from another thread: blocked calls return or throw promptly.
  virtual void cancel() noexcept = 0;
};

struct DepthAiEstimatorProvider final {
  std::function<bool(const std::string& model)> installed;
  // `gpu` false runs on the CPU, the retry after a GPU job fails outright.
  std::function<std::unique_ptr<DepthAiEstimator>(const std::string& model, bool gpu)> start;
};
// Installed by the application. Replacing it renews analyses that lacked a model.
void install_depth_ai_estimator(DepthAiEstimatorProvider);
// Exit only: stops every registered analysis and waits for its worker, so no worker
// outlives main(). Later requests start new analyses.
void stop_depth_ai_analyses();
[[nodiscard]] bool depth_ai_model_installed(const std::string& model);

// Fits a source frame into the model's input: the content rectangle of the RGB8 frame
// and of its depth. Shapes close to the input fill it, a slight stretch that keeps detail.
struct DepthAiContentRect final {
  std::size_t x{}, y{}, width{kDepthAiInputWidth}, height{kDepthAiInputHeight};
  friend bool operator==(const DepthAiContentRect&, const DepthAiContentRect&) = default;
};
[[nodiscard]] DepthAiContentRect depth_ai_content_rect(std::uint32_t source_width, std::uint32_t source_height) noexcept;
// Writes the frame, fitted and sRGB encoded, to kDepthAiInputWidth x Height x 3 bytes.
// Bars outside the content repeat its edge, which keeps the model from reading a border.
void depth_ai_input_frame(const ImagePixels&, std::span<std::uint8_t> rgb);

// Encoded depth of one frame: the content rectangle quantized to 16 bits and compressed.
[[nodiscard]] std::string encode_depth_ai_frame(std::span<const float> depth, const DepthAiContentRect&);
struct DepthAiFrameRange final {
  float low{}, high{}; // the frame's 1st and 99th percentile
};
[[nodiscard]] DepthAiFrameRange depth_ai_frame_range(std::string_view encoded);
// Decodes to opaque grey pixels, with [low, high] as the analysis range.
[[nodiscard]] std::shared_ptr<const ImagePixels> decode_depth_ai_frame(std::string_view encoded, float low, float high,
                                                                       DepthAiValues values = DepthAiValues::relative);

// The analysis key of a placed image or video's used source range.
[[nodiscard]] DepthAiAnalysisKey depth_ai_analysis_key(const ImageIntent&, std::string_view model);
// The shared analysis, started on first request and kept in a bounded registry. Null
// when the model is not installed or the source cannot be analyzed yet.
[[nodiscard]] std::shared_ptr<const DepthAiAnalysis> request_depth_ai_analysis(
    const std::shared_ptr<VideoFrameSource>& video, const DepthAiAnalysisKey&);
[[nodiscard]] std::shared_ptr<const DepthAiAnalysis> request_depth_ai_analysis(
    const std::shared_ptr<const ImagePixels>& still, const DepthAiAnalysisKey&);
// Advances whenever any analysis publishes frames or ends; UIs poll it to re-evaluate.
[[nodiscard]] std::uint64_t depth_ai_analysis_revision() noexcept;
} // namespace vecto::core
