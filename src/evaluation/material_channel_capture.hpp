#pragma once
// Material channels on meshes (docs/features/procedural-materials.md, section 9). The glTF
// frames of an evaluated scene name the Material channels their textures read; the evaluator
// captures each (the Material alone, showing that channel) and publishes the captures in
// EvaluatedScene::material_channels, where the renderers' live-artwork path draws them.

#include "vecto/core/evaluator.hpp"
#include "vecto/core/material_object_surface.hpp"

#include <memory>
#include <vector>

namespace vecto::core {

// The Material channel captures the glTF frames of `scene` read, each key once.
[[nodiscard]] std::vector<MaterialChannelRequest> material_channel_requests(const EvaluatedScene& scene);

// The packed metallic/roughness capture: `metallic` drawn into blue and `roughness` into green
// on the GPU (Channel Shuffle FX, added together), so renderer bindings stay those of an
// imported packed texture. A missing channel is packed as 1 (its default is the factor, see
// material_object_surface). Null when both are missing.
[[nodiscard]] std::shared_ptr<const EvaluatedScene> pack_material_channels(
    const Uuid& material, const std::shared_ptr<const EvaluatedScene>& metallic,
    const std::shared_ptr<const EvaluatedScene>& roughness);

}  // namespace vecto::core
