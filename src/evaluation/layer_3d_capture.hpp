#pragma once

#include "vecto/core/layer_3d_scene.hpp"

#include <span>

namespace vecto::core {
// Capture only complete layer subtrees; enclosing partial and unrelated layers stay absent.
void publish_layer_3d_capture(const Document&, EvaluatedScene&, std::span<const Uuid> roots,
                             const Uuid* excluded = nullptr, const Document* authored = nullptr);
// Strictly nested scope events, including zero-item boundaries at either endpoint.
[[nodiscard]] std::vector<std::size_t> layer_3d_capture_scopes(const EvaluatedScene&, std::size_t root_scope);
void remap_layer_3d_capture(const EvaluatedScene& source, EvaluatedScene& capture, const Layer3DSceneRemap&);
[[nodiscard]] bool same_layer_3d_capture(const EvaluatedScene&, const EvaluatedScene&);
}  // namespace vecto::core
