#pragma once
// Live channel textures of the 3D Preview panel (docs/features/procedural-materials.md, section
// 10). The Material channel captures the evaluator published for the shown surface
// (EvaluatedScene::material_channels) are drawn on the shared canvas device into exportable GPU
// images, exactly as for a mesh whose material tag links the Material (PathTracerArtwork, the 3D
// Layer path), and handed to the preview's Filament worker (set_canvas_frame_artwork). No pixels
// are read back, and an unchanged capture keeps its texture. UI thread.

#include "vecto/core/surface_material.hpp"

#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
struct EvaluatedScene;
}

namespace vecto::ui::windows {

class MaterialPreviewTextures final {
 public:
  MaterialPreviewTextures();
  ~MaterialPreviewTextures();
  MaterialPreviewTextures(const MaterialPreviewTextures&) = delete;
  MaterialPreviewTextures& operator=(const MaterialPreviewTextures&) = delete;

  // Draws the captures the program texture slots read from `scene` and hands them to the
  // renderer of frame owner `owner`. Returns whether they changed: the view then redraws.
  bool update(const core::EvaluatedScene& scene, const std::vector<core::ShaderTextureBinding>& textures,
              const core::Uuid& owner);
  // Whether every binding has its texture: false while a capture is not yet published.
  [[nodiscard]] bool ready() const noexcept;
  // Why a texture could not be drawn, empty otherwise.
  [[nodiscard]] const std::string& error() const noexcept;
  // Drops the textures, also the renderer's.
  void clear(const core::Uuid& owner);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto::ui::windows
