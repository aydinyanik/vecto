#pragma once
// Whether the canvas GPU renders 32-bit Compositing Precision, for UI notices. Free of
// Skia types; renderers decide per context (skia_compositing_precision.hpp).

#include <atomic>
#include <optional>

namespace vecto::renderer {
namespace detail {
inline std::atomic<int> canvas_full_precision{-1};  // -1 unknown, 0 unsupported, 1 supported
}  // namespace detail
// Recorded when the canvas GPU context is created.
inline void note_canvas_full_precision(bool supported) noexcept {
  detail::canvas_full_precision.store(supported ? 1 : 0, std::memory_order_relaxed);
}
// Empty until a canvas context exists; false where 32-bit falls back to 16-bit.
[[nodiscard]] inline std::optional<bool> canvas_full_precision() noexcept {
  const auto value = detail::canvas_full_precision.load(std::memory_order_relaxed);
  return value < 0 ? std::nullopt : std::optional<bool>{value == 1};
}
}  // namespace vecto::renderer
