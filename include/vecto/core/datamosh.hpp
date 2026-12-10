#pragma once
#include <cmath>
#include <cstdint>
#include <optional>

namespace vecto::core {
struct DatamoshSettings final {
#define DATAMOSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "datamosh_fields.inc"
#undef DATAMOSH_FIELD
  friend bool operator==(const DatamoshSettings&, const DatamoshSettings&) = default;
};
struct DatamoshPatch final {
#define DATAMOSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "datamosh_fields.inc"
#undef DATAMOSH_FIELD
  friend bool operator==(const DatamoshPatch&, const DatamoshPatch&) = default;
};
inline void apply_datamosh_patch(DatamoshSettings& value, const DatamoshPatch& patch) {
#define DATAMOSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "datamosh_fields.inc"
#undef DATAMOSH_FIELD
}
inline bool valid_datamosh(const DatamoshSettings& value) {
#define DATAMOSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!std::isfinite(value.MEMBER) || value.MEMBER < LOW || value.MEMBER > HIGH) return false;
#include "datamosh_fields.inc"
#undef DATAMOSH_FIELD
  return true;
}
} // namespace vecto::core
