#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace vecto::renderer {

// HDR-001 scene-to-display policy in linear output units (scRGB: 1.0 = 80 cd/m²).
// Scene value 1.0 (reference white) maps to `reference`; max(R,G,B) passes
// through unchanged up to `knee`, then follows a rational shoulder that is C1 at
// the knee, monotonic and approaches `peak` asymptotically. Scaling all channels
// by the same factor keeps hue and saturation ratios. No content-dependent
// exposure: the curve depends only on the target.
struct HdrDisplayMapping {
  float reference{1}, knee{1}, peak{1};
};

// `headroom` is target peak / reference white. The knee starts at reference
// white when the target has room for it, and never above 75% of the peak.
[[nodiscard]] inline HdrDisplayMapping hdr_display_mapping(float reference, float headroom) noexcept {
  const float peak = reference * std::max(headroom, 1.0F);
  return {reference, std::min(reference, 0.75F * peak), peak};
}

[[nodiscard]] inline float hdr_shoulder(float value, const HdrDisplayMapping& mapping) noexcept {
  if (value <= mapping.knee) return value;
  const float over = value - mapping.knee, room = mapping.peak - mapping.knee;
  return mapping.knee + room * over / (over + room);
}

// Per-window presentation choice; never authored, serialized or undoable.
enum class HdrPreference : std::uint8_t { automatic, sdr };

struct HdrOutputStatus {
  bool hdr{};           // the canvas currently presents HDR
  std::string detail;   // why SDR is shown, or the active encoding
  float reference_nits{}, peak_nits{};  // reported by the display; 0 = unknown
  float detected_peak_nits{};  // the display's own peak report; 0 = unknown
  bool peak_override{};        // peak_nits is the user's override for this monitor
  bool hdr_transport{};        // the output carries HDR, so a peak override applies
};

}  // namespace vecto::renderer
