#pragma once
#include "vecto/core/color.hpp"
#include <cstddef>
#include <memory>
#include <vector>

namespace vecto::application {
inline constexpr std::size_t maximum_color_samples = 1024;
struct ColorSamplePoint {
  int x{}, y{};
  bool operator==(const ColorSamplePoint&) const = default;
};
// UI/render-owner thread only. A GPU callback owns this data, never a widget.
// `ready` is private-to-publication staging; only `complete` may edit intent.
struct ColorSampleResult {
  enum class State { pending, ready, complete, failed, canceled };
  State state{State::pending};
  std::vector<core::Color> colors;
  void cancel() { state = State::canceled; colors.clear(); }
};
using ColorSampleRequest = std::shared_ptr<ColorSampleResult>;
}  // namespace vecto::application
