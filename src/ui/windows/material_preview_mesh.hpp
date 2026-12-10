#pragma once
// Preview meshes of the 3D Preview panel and the Materials panel thumbnails
// (docs/features/procedural-materials.md, section 10). They fit the unit cube around the
// origin, have two identical UV sets and tangents, so every texture slot maps across them.
// Plain geometry: no renderer or Qt types.

#include "vecto/core/gltf_source.hpp"

#include <memory>

namespace vecto::ui::windows {

enum class MaterialPreviewMesh { plane, cube, sphere, cylinder };

// One primitive of `mesh` drawn with material 0. `segments` divides round meshes around their
// axis and `rings` divides the sphere from pole to pole. `grid` divides each flat face (and
// the cylinder's side, height-wise) in both directions: vertices for Height displacement.
[[nodiscard]] core::GltfPrimitive material_preview_primitive(MaterialPreviewMesh mesh, unsigned segments = 64,
                                                             unsigned rings = 32, unsigned grid = 1);

// A source holding only that primitive (one mesh, one node, one scene) and a default material
// 0; the look is the resolved Material the frame gives it. The fingerprint names the mesh, so
// equal meshes share renderer resources.
[[nodiscard]] std::shared_ptr<core::GltfSource> material_preview_source(MaterialPreviewMesh mesh,
    unsigned segments = 64, unsigned rings = 32, unsigned grid = 1);

}  // namespace vecto::ui::windows
