#pragma once

#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class ImageTraceMode : std::uint8_t { color, monochrome };
inline std::string_view image_trace_mode_name(ImageTraceMode mode) noexcept {
  switch (mode) {
    case ImageTraceMode::color: return "color";
    case ImageTraceMode::monochrome: return "monochrome";
  }
  return {};
}
inline std::optional<ImageTraceMode> parse_image_trace_mode(std::string_view name) noexcept {
  if (name == "color") return ImageTraceMode::color;
  if (name == "monochrome") return ImageTraceMode::monochrome;
  return {};
}
// Children provide immutable decoded pixels. No sampled geometry belongs here.
struct ImageTraceIntent final {
  ImageTraceMode mode{ImageTraceMode::color};
  bool ignore_white{};
#define VECTO_TRACE_NUMBER(M, L, LOW, HIGH, D, I) std::conditional_t<I, std::uint32_t, double> M{D};
#include "vecto/core/image_trace_properties.inc"
#undef VECTO_TRACE_NUMBER
  friend bool operator==(const ImageTraceIntent&, const ImageTraceIntent&) = default;
};
template<class Intent, class Visitor>
bool visit_image_trace_number(Intent& value, std::string_view property, Visitor&& visit) {
#define VECTO_TRACE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (property == "image_trace." #M) { visit(value.M, double(LOW), double(HIGH)); return true; }
#include "vecto/core/image_trace_properties.inc"
#undef VECTO_TRACE_NUMBER
  return false;
}
inline bool valid_image_trace_intent(const ImageTraceIntent& value) noexcept {
  if (image_trace_mode_name(value.mode).empty()) return false;
#define VECTO_TRACE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (!std::isfinite(double(value.M)) || double(value.M) < LOW || double(value.M) > HIGH) return false;
#include "vecto/core/image_trace_properties.inc"
#undef VECTO_TRACE_NUMBER
  return true;
}
} // namespace vecto::core
