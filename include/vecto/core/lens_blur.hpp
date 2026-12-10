#pragma once
#include <cmath>
#include <optional>

namespace vecto::core {
struct LensBlurSettings final {
#define LENS_FIELD(MEMBER, DEFAULT, LOW, HIGH) double MEMBER{DEFAULT};
#include "lens_blur_fields.inc"
#undef LENS_FIELD
  bool operator==(const LensBlurSettings&) const = default;
};
struct LensBlurPatch final {
#define LENS_FIELD(MEMBER, DEFAULT, LOW, HIGH) std::optional<double> MEMBER{};
#include "lens_blur_fields.inc"
#undef LENS_FIELD
  bool operator==(const LensBlurPatch&) const = default;
};
inline bool valid_lens_blur(const LensBlurSettings& value) noexcept {
#define LENS_FIELD(MEMBER, DEFAULT, LOW, HIGH) \
  if (!std::isfinite(value.MEMBER) || value.MEMBER < LOW || value.MEMBER > HIGH) return false;
#include "lens_blur_fields.inc"
#undef LENS_FIELD
  return true;
}
inline void apply_lens_blur_patch(LensBlurSettings& value, const LensBlurPatch& patch) {
#define LENS_FIELD(MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "lens_blur_fields.inc"
#undef LENS_FIELD
}
} // namespace vecto::core
