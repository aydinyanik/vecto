#include "skia_scene_draw_internal.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkVertices.h"

#include <cstdint>
#include <unordered_map>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {

constexpr std::size_t kMaximumChunkVertices = 65535U;
constexpr std::size_t kMaximumChunkTriangles = 65535U;

struct MeshChunkBuilder final {
  std::vector<SkPoint> positions;
  std::vector<SkPoint> texture_coordinates;
  std::vector<std::uint16_t> indices;
  std::unordered_map<std::uint32_t, std::uint16_t> local_indices;

  void clear() {
    positions.clear();
    texture_coordinates.clear();
    indices.clear();
    local_indices.clear();
  }
};

sk_sp<SkVertices> finish_chunk(const MeshChunkBuilder& chunk) {
  if (chunk.indices.empty()) return {};
  return SkVertices::MakeCopy(
      SkVertices::kTriangles_VertexMode,
      static_cast<int>(chunk.positions.size()), chunk.positions.data(),
      chunk.texture_coordinates.data(), nullptr,
      static_cast<int>(chunk.indices.size()), chunk.indices.data());
}

void append_vertex(MeshChunkBuilder& chunk,
                   const core::MaterialParameterMesh& mesh,
                   std::uint32_t global_index) {
  const auto found = chunk.local_indices.find(global_index);
  if (found != chunk.local_indices.end()) {
    chunk.indices.push_back(found->second);
    return;
  }
  const auto local_index = static_cast<std::uint16_t>(chunk.positions.size());
  const auto& vertex = mesh.vertices[global_index];
  chunk.positions.push_back(SkPoint::Make(
      static_cast<SkScalar>(vertex.position.x),
      static_cast<SkScalar>(vertex.position.y)));
  chunk.texture_coordinates.push_back(SkPoint::Make(
      static_cast<SkScalar>(vertex.rest_position.x),
      static_cast<SkScalar>(vertex.rest_position.y)));
  chunk.local_indices.emplace(global_index, local_index);
  chunk.indices.push_back(local_index);
}

}  // namespace

bool draw_material_parameter_mesh(
    SkCanvas& canvas, const core::MaterialParameterMesh* mesh,
    const std::shared_ptr<const core::CanonicalPath>& clip_path,
    const SkPaint& paint, SceneDrawMetrics& metrics) {
  if (!mesh || mesh->vertices.empty() || mesh->indices.empty() ||
      mesh->indices.size() % 3U != 0U) {
    if (mesh) ++metrics.material_mapping_fallbacks;
    return false;
  }
  for (const auto index : mesh->indices) {
    if (index >= mesh->vertices.size()) {
      ++metrics.material_mapping_fallbacks;
      return false;
    }
  }

  // SkVertices uses uint16 indices. Partition a larger final-quality mapping
  // into independently indexed chunks, but build every chunk before drawing so
  // allocation failure cannot publish a partial material deformation.
  std::vector<sk_sp<SkVertices>> chunks;
  MeshChunkBuilder chunk;
  chunk.positions.reserve(kMaximumChunkVertices);
  chunk.texture_coordinates.reserve(kMaximumChunkVertices);
  chunk.indices.reserve(kMaximumChunkTriangles * 3U);
  chunk.local_indices.reserve(kMaximumChunkVertices);
  const auto flush = [&]() -> bool {
    if (chunk.indices.empty()) return true;
    auto vertices = finish_chunk(chunk);
    if (!vertices) return false;
    chunks.push_back(std::move(vertices));
    chunk.clear();
    return true;
  };
  for (std::size_t first = 0; first < mesh->indices.size(); first += 3U) {
    std::size_t new_vertices{};
    for (std::size_t offset = 0; offset < 3U; ++offset)
      new_vertices += !chunk.local_indices.contains(mesh->indices[first + offset]);
    if (chunk.positions.size() + new_vertices > kMaximumChunkVertices ||
        chunk.indices.size() / 3U >= kMaximumChunkTriangles) {
      if (!flush()) {
        ++metrics.material_mapping_fallbacks;
        return false;
      }
    }
    append_vertex(chunk, *mesh, mesh->indices[first]);
    append_vertex(chunk, *mesh, mesh->indices[first + 1U]);
    append_vertex(chunk, *mesh, mesh->indices[first + 2U]);
  }
  if (!flush()) {
    ++metrics.material_mapping_fallbacks;
    return false;
  }

  canvas.save();
  if (clip_path) canvas.clipPath(cached_sk_path(clip_path, metrics), artwork_antialias());
  for (const auto& vertices : chunks) {
    canvas.drawVertices(vertices, SkBlendMode::kSrcOver, paint);
    ++metrics.draw_calls;
  }
  canvas.restore();
  ++metrics.material_mapping_meshes;
  metrics.material_mapping_triangles += mesh->indices.size() / 3U;
  if (mesh->folded) ++metrics.material_mapping_folds;
  return true;
}

void draw_material_mesh_or_path(
    SkCanvas& canvas, const core::MaterialParameterMesh* mesh,
    const std::shared_ptr<const core::CanonicalPath>& path,
    const SkPaint& paint, SceneDrawMetrics& metrics) {
  if (draw_material_parameter_mesh(canvas, mesh, path, paint, metrics)) return;
  canvas.drawPath(cached_sk_path(path, metrics), paint);
  ++metrics.draw_calls;
}

}  // namespace vecto::renderer::detail
