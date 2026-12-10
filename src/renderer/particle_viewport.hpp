#pragma once
#include <cstdint>

namespace vecto::renderer {

// Per-view presentation state; never authored, animated or used by output.
// Skia-free so presenter headers can name it without pulling in Skia.
struct ParticleViewport final {
  enum class Mode { full, points, preview };
  Mode mode{Mode::full};
  std::uint32_t fraction{4194304}; // Q0.24; 25% stable-ID selection.
  bool editing{}, playback{};
  [[nodiscard]] std::uint32_t threshold() const noexcept {
    return !playback && (editing || mode==Mode::preview) ? fraction : 16777216U;
  }
  [[nodiscard]] bool exact() const noexcept { return threshold()==16777216U && mode!=Mode::points; }
  bool operator==(const ParticleViewport&) const = default;
};

}  // namespace vecto::renderer
