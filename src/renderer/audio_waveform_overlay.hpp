#pragma once
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::renderer {
// A clip's waveform drawn along one Curve Probe (AFX-003a), in canvas world
// coordinates. `upper` and `lower` are the envelope edges per sample, already offset
// along the curve normal by the caller's screen-constant height. Editor-only overlay.
struct AudioWaveformOverlay final {
  std::vector<core::Point> upper, lower;
  std::vector<std::uint8_t> clipped;                   // per sample: level above 0 dBFS (AFX-003c)
  std::optional<std::array<core::Point, 2>> playhead;  // a short tick across the curve
  std::optional<std::array<core::Point, 2>> seam;      // closed curves: where the traversal starts
  bool selected{};
  // Start/End (circles) and Offset (diamond) handles on the curve (AFX-003b).
  struct Handle final {
    core::Point position{};
    std::uint8_t kind{};  // 0 Start, 1 End, 2 Offset
    bool active{};
    friend bool operator==(const Handle&, const Handle&) = default;
  };
  std::vector<Handle> handles;
  friend bool operator==(const AudioWaveformOverlay&, const AudioWaveformOverlay&) = default;
};
}  // namespace vecto::renderer
