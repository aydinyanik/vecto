#include "vecto/core/dimension.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
const DimensionIntent* dimension_of(const Document& document, const Uuid& id) noexcept {
  const auto* group = document.find_group(id);
  return group && group->dimension ? &*group->dimension : nullptr;
}
DimensionIntent* mutable_dimension_of(Document& document, const Uuid& id) noexcept {
  auto* group = document.mutable_find<GroupIntent>(id);
  return group && group->dimension ? &*group->dimension : nullptr;
}
bool valid_dimension(const DimensionIntent& value) noexcept {
  const auto valid_endpoint = [](const PointAttachment& p) {
    return is_uuid_v7(p.object.text()) &&
        ((!p.anchor.empty() && is_uuid_v7(p.anchor.text()) && !p.semantic) || (p.anchor.empty() && p.semantic));
  };
  if (!valid_endpoint(value.start) || !valid_endpoint(value.end) || value.font_family.empty() || !valid_utf8(value.font_family) ||
      std::size_t(value.mode) >= kDimensionModes.size() || std::size_t(value.unit) >= kDimensionUnits.size() ||
       std::size_t(value.text_orientation) >= kDimensionTextOrientations.size() ||
       std::size_t(value.font_style) >= kDimensionFontStyles.size()) return false;
  for (const auto& spec : kDimensionNumbers) {
    const double n = value.*spec.member;
    if (!std::isfinite(n) || n < spec.minimum || n > spec.maximum || (spec.integral && n != std::round(n))) return false;
  }
  return true;
}
bool valid_dimension_group(const GroupIntent& group) noexcept {
  return !group.dimension || (valid_dimension(*group.dimension) && !group.layout && !group.filter_layer &&
      !group.recording && !group.perspective && !group.pattern && !group.live_paint && !group.editorial &&
      !group.composition && !group.camera && !group.alembic && !group.alembic_proxy && !group.drawing_sheet && !group.bone);
}
} // namespace vecto::core
