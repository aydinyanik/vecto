#include "dimension_conversion.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/point_identity.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
void remap_dimension_attachments(Document& doc, const Uuid& source, const PathIntent& replacement) {
  std::vector<SemanticPoint> controls;
  if (const auto* primitive = doc.find_primitive(source)) controls = primitive_semantic_points(*primitive);
  std::unordered_map<std::uint32_t, Uuid> anchors;
  for (const auto& control : controls) {
    std::optional<Uuid> match;
    bool ambiguous = false;
    const double tolerance = 1e-9 * std::max({1., std::abs(control.position.x), std::abs(control.position.y)});
    for (const auto& contour : replacement.contours) for (const auto& anchor : contour.anchors)
      if (std::hypot(anchor.position.x - control.position.x, anchor.position.y - control.position.y) <= tolerance) {
        if (match) ambiguous = true;
        match = anchor.id;
      }
    if (match && !ambiguous) anchors.emplace(control.point_id, *match);
  }
  std::vector<std::pair<Uuid, DimensionIntent>> updates;
  for (const auto& group : doc.groups()) if (group.dimension) {
    auto dimension = *group.dimension;
    for (auto* endpoint : {&dimension.start, &dimension.end}) if (endpoint->object == source && endpoint->anchor.empty()) {
      if (const auto found = anchors.find(endpoint->semantic); found != anchors.end()) {
        endpoint->anchor = found->second; endpoint->semantic = 0;
      }
    }
    if (dimension != *group.dimension) updates.emplace_back(group.id, std::move(dimension));
  }
  // Gather first: document families can detach their copy-on-write storage.
  for (auto& [owner, dimension] : updates) *mutable_dimension_of(doc, owner) = std::move(dimension);
}
}
