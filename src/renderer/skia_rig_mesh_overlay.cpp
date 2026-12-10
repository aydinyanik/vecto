#include "skia_rig_mesh_overlay.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"

namespace vecto::renderer {
namespace {
constexpr SkColor kMesh = SkColorSetARGB(150, 255, 214, 64);
constexpr SkColor kMeshShadow = SkColorSetARGB(70, 0, 0, 0);

SkPoint physical(const core::CanvasProjection& projection, core::Point world) {
  const auto p = projection.world_to_physical(world);
  return {float(p.x), float(p.y)};
}
}  // namespace

void draw_rig_mesh_overlay(SkCanvas& canvas, const core::CanvasProjection& projection, const CanvasOverlay& overlay,
                           double device_scale) {
  if (overlay.rig_meshes.empty()) return;
  const auto scale = float(device_scale);
  SkPaint line;
  line.setAntiAlias(true);
  line.setStyle(SkPaint::kStroke_Style);
  line.setStrokeWidth(0);
  for (const auto& mesh : overlay.rig_meshes) {
    if (!mesh) continue;
    SkPathBuilder edges;
    for (std::size_t i = 0; i + 1 < mesh->edges.size(); i += 2) {
      edges.moveTo(physical(projection, mesh->points[mesh->edges[i]]));
      edges.lineTo(physical(projection, mesh->points[mesh->edges[i + 1]]));
    }
    // Hairlines: a wide stroke of thousands of edges falls back to a CPU-rasterized mask
    // every frame of a drag; GPU hairlines stay cheap. The shadow sits one pixel lower right.
    const auto path = edges.detach();
    line.setColor(kMeshShadow);
    canvas.drawPath(path.makeOffset(scale, scale), line);
    line.setColor(kMesh);
    canvas.drawPath(path, line);
  }
}
}  // namespace vecto::renderer
