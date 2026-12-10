#include "skia_curvature_material.hpp"
#include "skia_curvature_shader.hpp"
#include "skia_render_caches.hpp"
#include "../evaluation/curvature_analysis.hpp"
#include <array>
#include <cmath>

namespace vecto::renderer::detail {
namespace {
struct Binding {
  std::vector<std::weak_ptr<const core::CanonicalPath>> paths;
  std::vector<core::AffineTransform> transforms;
  std::vector<bool> occluders;
  core::AffineTransform metric;
  core::EvaluationQuality quality{};
  std::shared_ptr<const core::CurvatureAnalysis> analysis;
};
struct Cache { std::array<Binding, 16> entries; std::size_t next{}; };
}  // namespace

sk_sp<SkShader> curvature_coordinate_shader(const core::FillMaterialIntent& material, const core::DrawItem& item,
    const std::shared_ptr<const core::CanonicalPath>& self, const std::vector<core::EvaluatedSdfSource>& sources,
    core::EvaluationQuality quality, double device_scale) {
  // QR metric removes translation and rotation, retaining the full world-space
  // distance under nonuniform scale, shear and mirroring. Moving a clone reuses data.
  const auto& w = item.world_matrix;
  const double x = std::hypot(w.a, w.b);
  if (x <= 1e-12) return {};
  const core::AffineTransform metric{x, 0, (w.a * w.c + w.b * w.d) / x, (w.a * w.d - w.b * w.c) / x, 0, 0};
  if (std::abs(metric.d) <= 1e-12) return {};
  std::vector<std::shared_ptr<const core::CanonicalPath>> paths;
  std::vector<core::AffineTransform> transforms;
  std::vector<bool> occluders;
  if (!material.curvature_source && self) { paths.push_back(self); transforms.push_back({}); occluders.push_back(false); }
  for (const auto& source : sources) {
    if (!source.path || (!source.occluder && !material.curvature_source)) continue;
    paths.push_back(source.path); transforms.push_back(source.source_to_local); occluders.push_back(source.occluder);
  }
  if (std::ranges::find(occluders, false) == occluders.end()) return {};
  auto& cache = render_caches().get<Cache>();
  std::shared_ptr<const core::CurvatureAnalysis> analysis;
  for (const auto& entry : cache.entries) {
    if (!entry.analysis || entry.metric != metric || entry.quality != quality || entry.transforms != transforms ||
        entry.occluders != occluders || entry.paths.size() != paths.size()) continue;
    bool equal = true;
    for (std::size_t i = 0; equal && i < paths.size(); ++i) equal = entry.paths[i].lock() == paths[i];
    if (equal) { analysis = entry.analysis; break; }
  }
  if (!analysis) {
    core::CurvatureAnalysisInput input;
    input.settings = material.curvature; input.quality = quality;
    for (std::size_t i = 0; i < paths.size(); ++i) {
      auto path = core::transform_canonical_path(paths[i], core::compose(metric, transforms[i]));
      (occluders[i] ? input.occluders : input.sources).push_back(std::move(path));
    }
    analysis = core::CurvatureAnalysis::analyze(input);
    if (!analysis) return {};
    auto& entry = cache.entries[cache.next]; cache.next = (cache.next + 1) % cache.entries.size();
    entry = {{}, transforms, occluders, metric, quality, analysis};
    for (const auto& path : paths) entry.paths.push_back(path);
  }
  const double band = std::sqrt(std::abs(metric.a * metric.d)) / std::max(device_scale, 1e-9);
  return curvature_ramp_shader(curvature_lobes_shader(*analysis, material.curvature, metric, band), material.curvature_mapping);
}
}  // namespace vecto::renderer::detail
