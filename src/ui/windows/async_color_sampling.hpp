#pragma once
#include "screen_color_sampling.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <utility>

namespace vecto::ui::windows {
// Bounded explicit readback, polled on the UI thread. No widget is captured by
// GPU callbacks. Destruction/cancel invalidates every outstanding request.
class ScreenColorReadback final {
 public:
  using Completed = std::function<void(std::optional<std::vector<core::Color>>)>;
  ScreenColorReadback();
  ~ScreenColorReadback();
  bool busy() const;
  void cancel();
  void start(const std::vector<CanvasColorSample>& samples, Completed completed);
 private:
  struct Group {
    std::uint64_t source{}, revision{};
    std::vector<std::size_t> indices;
    std::vector<application::ColorSamplePoint> points;
    application::ColorSampleRequest request;
  };
  void poll();
  void finish(bool success);
  QTimer timer_;
  QElapsedTimer age_;
  Completed completed_;
  std::vector<Group> groups_;
  std::vector<core::Color> colors_;
};

// A swatch keeps one in-flight read and one newest position. Release drains that
// final position; Escape/destruction cancels immediately and drops late results.
class ColorSamplingGesture final {
 public:
  ~ColorSamplingGesture();
  void request(CanvasColorSample point, std::function<void(core::Color)> preview);
  void finish(std::function<void(bool)> completed);
  void cancel();
 private:
  void dispatch();
  void drained();
  ScreenColorReadback readback_;
  std::optional<CanvasColorSample> latest_;
  std::function<void(core::Color)> preview_;
  std::function<void(bool)> finishing_;
  bool valid_{};
  std::shared_ptr<int> lifetime_{std::make_shared<int>(0)};
};
}  // namespace vecto::ui::windows
