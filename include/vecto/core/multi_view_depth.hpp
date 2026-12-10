#pragma once
// Multi-view depth (motion-tracking.md 4.12, 11.4): a learned model (VGGT) that reads a short window
// of frames together and returns, for every frame, a depth map with its confidence and the model's
// own estimate of that frame's camera. Dense Point Cloud uses the depth (scaled to the camera solve),
// Camera Track uses the field of view as its focal-length prior. The application installs the
// provider; the model runs in vecto-depth-worker, never inside Vecto.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
// The model's input side. A frame's longer side is scaled to it and the shorter one rounded to a
// multiple of 14, keeping the aspect; the worker pads the rest of the square input.
inline constexpr std::uint32_t kMultiViewDepthSide = 518;

// The input size of a source frame: the longer side kMultiViewDepthSide, the shorter in multiples of 14.
[[nodiscard]] std::array<std::uint32_t, 2> multi_view_depth_input_size(std::uint32_t source_width,
    std::uint32_t source_height) noexcept;

// One frame of a window: sRGB bytes, three per pixel, at multi_view_depth_input_size().
struct MultiViewDepthFrame final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> rgb;
};

// What the model measured on one frame of a window, at that frame's input size.
struct MultiViewDepthResult final {
  std::uint32_t width{}, height{};
  // Depth along the camera axis in the window's own units (one scale per window), row-major.
  std::vector<float> depth;
  // The model's confidence per pixel (at least 1; low on sky and on surfaces it could not see).
  std::vector<float> confidence;
  // The model's camera for this frame: world -> camera rotation (row-major) and translation,
  // in the window's own frame and units, and the focal length in input pixels.
  std::array<double, 9> rotation{};
  std::array<double, 3> translation{};
  double focal{};
};

// One running model. All calls may block and throw std::runtime_error on failure.
class MultiViewDepthEstimator {
 public:
  virtual ~MultiViewDepthEstimator() = default;
  // The largest window the model runs reliably on this device.
  [[nodiscard]] virtual std::size_t max_window() const noexcept = 0;
  // One result per frame, in order. Frames must share one input size.
  [[nodiscard]] virtual std::vector<MultiViewDepthResult> estimate(std::span<const MultiViewDepthFrame> frames) = 0;
  // "GPU" or "CPU"; may change after a failed GPU run.
  [[nodiscard]] virtual std::string device() const = 0;
  // Ends the model from another thread: a blocked estimate() throws promptly.
  virtual void cancel() noexcept = 0;
};

struct MultiViewDepthProvider final {
  std::function<bool()> installed;
  std::function<std::unique_ptr<MultiViewDepthEstimator>()> start;
};

// Installed by the application whenever the AI folder changes.
void install_multi_view_depth(MultiViewDepthProvider);
[[nodiscard]] bool multi_view_depth_installed();
// A new model process; null when no multi-view depth model is installed.
[[nodiscard]] std::unique_ptr<MultiViewDepthEstimator> start_multi_view_depth();
}  // namespace vecto::core
