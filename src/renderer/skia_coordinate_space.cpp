#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkVertices.h"
#include <algorithm>

namespace vecto::renderer::detail {
sk_sp<SkShader> coordinate_space_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  const auto& mesh = effect.coordinate_mesh;
  const SkSamplingOptions sampling(effect.coordinate_space.sampling == core::CoordinateSampling::crisp ?
      SkFilterMode::kNearest : SkFilterMode::kLinear);
  if (mesh.vertices.empty()) return input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  const int aa = quality != core::EvaluationQuality::interactive && target.width() <= 2048 && target.height() <= 2048 ? 2 : 1;
  auto output = target.makeSurface(working_surface_info(target.width()*aa, target.height()*aa));
  if (!output) return {};
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      std::size_t(output->width())*output->height()*working_surface_bytes_per_pixel());
  auto* canvas = output->getCanvas(); canvas->clear(SK_ColorTRANSPARENT); canvas->scale(float(aa),float(aa));
  SkPaint paint;
  paint.setShader(input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, sampling));
  // Source-over preserves transparent overlaps. Resolve shared triangle edges
  // together, rather than independently antialiasing each piece/triangle.
  paint.setAntiAlias(false);
  constexpr std::size_t chunk = 65535; // divisible by three; bounded upload scratch
  std::vector<SkPoint> positions, textures;
  positions.reserve(std::min(chunk,mesh.vertices.size())); textures.reserve(positions.capacity());
  for (std::size_t begin=0;begin<mesh.vertices.size();begin+=chunk) {
    const auto end=std::min(begin+chunk,mesh.vertices.size());
    positions.clear(); textures.clear();
    for (auto i=begin;i<end;++i) {
      const auto& v=mesh.vertices[i];
      positions.push_back({float((v.x+mesh.origin.x-bounds.x)*scale),float((v.y+mesh.origin.y-bounds.y)*scale)});
      textures.push_back({float((v.u+mesh.origin.x-bounds.x)*scale),float((v.v+mesh.origin.y-bounds.y)*scale)});
    }
    const auto vertices=SkVertices::MakeCopy(SkVertices::kTriangles_VertexMode, int(positions.size()),
        positions.data(),textures.data(),nullptr);
    if (!vertices) return {};
    canvas->drawVertices(vertices,SkBlendMode::kModulate,paint); ++metrics.draw_calls;
  }
  const auto result=output->makeImageSnapshot();
  const auto resolve=SkMatrix::Scale(1.f/aa,1.f/aa);
  return result?result->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear),&resolve):nullptr;
}
} // namespace vecto::renderer::detail
