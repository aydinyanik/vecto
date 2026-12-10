#pragma once
#include <cmath>
#include <cstdint>
#include <optional>

namespace vecto::core {
// Ink spreads outward from the source as an arrival-time front. Reach bounds
// the travelled distance, so the evaluated bounds are finite at every frame.
struct InkBleedSettings final {
#define INK_BLEED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "ink_bleed_fields.inc"
#undef INK_BLEED_FIELD
  friend bool operator==(const InkBleedSettings&, const InkBleedSettings&) = default;
};
struct InkBleedPatch final {
#define INK_BLEED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "ink_bleed_fields.inc"
#undef INK_BLEED_FIELD
  friend bool operator==(const InkBleedPatch&, const InkBleedPatch&) = default;
};
inline void apply_ink_bleed_patch(InkBleedSettings& value, const InkBleedPatch& patch) {
#define INK_BLEED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "ink_bleed_fields.inc"
#undef INK_BLEED_FIELD
}
inline bool valid_ink_bleed(const InkBleedSettings& value) {
#define INK_BLEED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!std::isfinite(value.MEMBER) || value.MEMBER < LOW || value.MEMBER > HIGH) return false;
#include "ink_bleed_fields.inc"
#undef INK_BLEED_FIELD
  return true;
}
} // namespace vecto::core
