#pragma once

#include "include/core/SkBlender.h"
#include "include/core/SkColor.h"
#include "include/core/SkMesh.h"
#include "include/core/SkRect.h"
#include "include/core/SkShader.h"
#include "vecto/geometry/brush.hpp"

#include <span>
#include <vector>

class SkCanvas;
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
struct BrushMesh final {
  sk_sp<SkMesh::VertexBuffer> vertices;
  SkRect bounds{};
  std::size_t vertex_count{}, bytes{};
  int tip_size{};
};
// Automatic round tips share one coverage texture and one ordered float-color
// mesh. Artwork, non-round tips, and final output retain exact vector rendering.
bool draw_brush_mesh(SkCanvas&, const geometry::BrushCoverage&,
                     std::span<const SkColor4f>, BrushMesh&, SceneDrawMetrics&);
// Image tips: the coverage's tip image as white premultiplied coverage, sampled
// in image pixels. Marks with a tip frame draw it tinted by their color.
[[nodiscard]] sk_sp<SkShader> brush_image_tip_shader(const core::BrushTextureImage& image);
[[nodiscard]] sk_sp<SkShader> brush_contact_shader(const geometry::BrushCoverage&);
// Ganesh: every image-tip mark in one ordered float-color mesh (fan triangles of
// its convex contours, image uv per vertex). False when unavailable.
bool draw_brush_image_mesh(SkCanvas&, const geometry::BrushCoverage&,
                           std::span<const SkColor4f>, BrushMesh&, SceneDrawMetrics&, const sk_sp<SkShader>& contact);
// Glazes: the image-tip marks in groups whose bounds never overlap, one mesh per group
// drawn with `blender`, so no draw reads pixels it writes itself. `blender` must not
// depend on draw order (the maximum). `meshes` caches the groups. False when unavailable.
bool draw_brush_image_mesh_groups(SkCanvas&, const geometry::BrushCoverage&,
                                  std::span<const SkColor4f>, std::vector<BrushMesh>& meshes, SceneDrawMetrics&,
                                  const sk_sp<SkShader>& contact, const sk_sp<SkBlender>& blender);
void clear_brush_mesh_cache();
}  // namespace detail
}  // namespace vecto::renderer
