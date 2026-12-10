#include "path_tracer_views.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/layer_3d_scene.hpp"

namespace vecto::ui::windows {
std::vector<PathTracerController::ArtboardView> path_tracer_views(const core::EvaluatedScene& scene,
    const core::Document& sampled, const core::EditorCameraView* navigation, const core::CanvasProjection& projection,
    unsigned physical_width, unsigned physical_height) {
  std::vector<PathTracerController::ArtboardView> views;
  for (const auto& published:scene.artboards) {
    const auto* artboard=sampled.find_artboard(published.id);
    PathTracerController::ArtboardView entry{published.id,{}, {}};
    std::optional<core::CameraView> evaluated;
    if (scene.layers_3d)
      for (const auto& layer:scene.layers_3d->layers)
        if (layer.key.artboard==published.id && layer.camera) { evaluated=layer.camera; break; }
    const auto camera=!artboard?std::nullopt:navigation && navigation->artboard==published.id?std::optional{navigation->camera}:
        evaluated?evaluated:core::output_camera_view(sampled,*artboard,&entry.error);
    if (camera) entry.view=PathTracerController::View{published.id,*camera,core::affine_from(artboard->transform),
        projection,physical_width,physical_height};
    else entry.error="No camera"+(entry.error.empty()?std::string{}:": "+entry.error);
    views.push_back(std::move(entry));
  }
  return views;
}
}
