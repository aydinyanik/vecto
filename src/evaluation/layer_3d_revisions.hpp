#pragma once

#include "vecto/core/layer_3d_scene.hpp"
#include <unordered_map>

namespace vecto::core {
struct EvaluatedPaintScope;
struct Layer3DRevisionScopeHash final {
  std::size_t operator()(const Layer3DPaintScopeId& value) const noexcept {
    return SolidFrameOccurrenceHash{}(value.occurrence) ^ (std::size_t(value.owner.handle()) << 1) ^ std::size_t(value.filter_layer);
  }
};
struct Layer3DRevisionHistory final {
  explicit Layer3DRevisionHistory(const EvaluatedScene*);
  std::unordered_map<Layer3DKey, const Layer3DScope*, Layer3DKeyHash> layers;
  std::unordered_map<Layer3DPaintScopeId, const EvaluatedPaintScope*, Layer3DRevisionScopeHash> scopes;
};
void update_layer_3d_revisions(const Document&, const EvaluatedScene&,
    Layer3DScope&, const EvaluatedScene* previous, const Layer3DRevisionHistory&);
}  // namespace vecto::core
