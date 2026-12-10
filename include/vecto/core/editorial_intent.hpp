#pragma once
#include "vecto/core/document_primitives.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Interchange coordinates retain their own rates. These are structural data,
// not sampled properties. VideoIntent remains the sole clip timing authority.
struct EditorialTime final {
  double value{}, rate{24};
  double seconds() const noexcept { return value / rate; }
  friend bool operator==(const EditorialTime&, const EditorialTime&) = default;
};
struct EditorialMarker final {
  Uuid id{make_uuid_v7()};
  std::string name, color;
  EditorialTime start, duration;
  friend bool operator==(const EditorialMarker&, const EditorialMarker&) = default;
};
struct EditorialContainer final {
  EditorialTime origin;
  // Retains empty tracks and trailing gaps; clips can extend this endpoint.
  EditorialTime duration;
  std::vector<EditorialMarker> markers;
  bool audio{}; // Structural track kind; never an animated enum.
  friend bool operator==(const EditorialContainer&, const EditorialContainer&) = default;
};
// What an image sequence shows for a frame its files do not provide. A stored source
// setting like an image's input space; not animated.
enum class ImageSequenceMissing : std::uint8_t { hold, transparent, error };
inline constexpr std::array<std::string_view, 3> kImageSequenceMissingNames{"hold", "transparent", "error"};
struct ImageSequenceIntent final {
  std::string prefix, suffix;
  std::int32_t start_frame{}, frame_step{1}, padding{4};
  double rate{24};
  // Place chooses Hold; an edit list names its own frames, so it asks for them all.
  ImageSequenceMissing missing{ImageSequenceMissing::error};
  friend bool operator==(const ImageSequenceIntent&, const ImageSequenceIntent&) = default;
};
struct EditorialMedia final {
  EditorialTime origin;
  bool missing_reference{};
  std::optional<ImageSequenceIntent> sequence;
  std::vector<EditorialMarker> markers;
  bool audio{};
  double gain{1};
  bool muted{};
  friend bool operator==(const EditorialMedia&, const EditorialMedia&) = default;
};
inline bool valid_editorial_time(const EditorialTime& t) noexcept {
  return std::isfinite(t.value) && std::isfinite(t.rate) && t.rate > 0 && t.rate <= 1000000 &&
      std::abs(t.seconds()) <= 1000000;
}
// Nearest whole frame of `t` on a timeline running at `fps`.
inline std::int32_t editorial_frame(const EditorialTime& t, double fps) noexcept {
  return static_cast<std::int32_t>(std::clamp(std::round(t.seconds() * fps), -1000000.0, 1000000.0));
}
// OTIO sequence markers count from the sequence origin; artboard markers are in timeline time.
inline void shift_editorial_markers(std::vector<EditorialMarker>& markers, double seconds) noexcept {
  for (auto& m : markers) m.start.value += seconds * m.start.rate;
}
inline bool valid_editorial_markers(const std::vector<EditorialMarker>& markers) noexcept {
  if (markers.size() > 10000) return false;
  for (const auto& m : markers)
    if (!is_uuid_v7(m.id.text()) || m.name.size() > 32768 || m.color.size() > 128 ||
        !valid_editorial_time(m.start) || !valid_editorial_time(m.duration) || m.duration.value < 0) return false;
  return true;
}
inline bool valid_editorial(const EditorialContainer& v) noexcept {
  return valid_editorial_time(v.origin) && valid_editorial_time(v.duration) &&
      v.duration.value >= 0 && valid_editorial_markers(v.markers);
}
inline bool valid_editorial(const EditorialMedia& v) noexcept {
  if (!valid_editorial_time(v.origin) || !valid_editorial_markers(v.markers) ||
      !std::isfinite(v.gain) || v.gain < 0 || v.gain > 4 || (v.audio && v.sequence)) return false;
  if (!v.sequence) return true;
  const auto& s = *v.sequence;
  return s.prefix.size() <= 32768 && !s.suffix.empty() && s.suffix.size() <= 128 &&
      s.frame_step > 0 && s.frame_step <= 1000000 && s.padding >= 0 && s.padding <= 16 &&
      std::isfinite(s.rate) && s.rate > 0 && s.rate <= 240 &&
      s.prefix.find_first_of("/\\") == std::string::npos && s.suffix.find_first_of("/\\") == std::string::npos;
}
} // namespace vecto::core
