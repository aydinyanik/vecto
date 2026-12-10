#pragma once
// The surface the 3D Preview panel shows (docs/features/procedural-materials.md, section 10).
// Lit shows the graph a mesh gets when the Material is dropped on it (shader-graph.md 4.7,
// core::material_object_graph), so the preview matches an assigned mesh; a Display choice
// shows that output, or the Viewer, unlit. Every texture is a live channel capture the
// evaluator publishes in EvaluatedScene::material_channels, which `requests` asks for.
// View state only: nothing here is authored or saved. Lit displaces by the Material's
// Displacement, Displacement Scale and Midlevel (shader-graph.md SG-007), diced to the
// panel's Dicing Rate (core::GltfFrame::dicing_rate).

#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_object_surface.hpp"

#include <optional>
#include <vector>

namespace vecto::core {
class Document;
}

namespace vecto::ui::windows {

struct MaterialPreviewSurface final {
  // The compiled graph; its program's texture table holds the channel captures.
  core::ResolvedSurfaceMaterial material;
  // The channel captures the material's bindings read (EvaluationCommands::set_material_channel_preview).
  std::vector<core::MaterialChannelRequest> requests;
  friend bool operator==(const MaterialPreviewSurface&, const MaterialPreviewSurface&) = default;
};

// `display`: none for Lit, else the chosen output or Viewer. `tiling` repeats the textures
// across the mesh's UVs.
[[nodiscard]] MaterialPreviewSurface material_preview_surface(const core::Document& document,
                                                              const core::Uuid& material,
                                                              const std::optional<core::GraphChannelView>& display,
                                                              double tiling);

}  // namespace vecto::ui::windows
