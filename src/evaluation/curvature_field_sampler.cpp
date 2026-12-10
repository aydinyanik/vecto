#include "curvature_field_sampler.hpp"

#include "curve_reference.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

bool descends_from(const Document& document, Uuid id, const Uuid& ancestor) {
  for (auto parent = document.parent_of(id); parent; parent = document.parent_of(*parent))
    if (*parent == ancestor) return true;
  return false;
}

// Appends each root's evaluated regions; false when a listed root yields none.
bool append_regions(const EvalContext& eval, const Document& document, const std::vector<Uuid>& roots,
                    std::vector<std::shared_ptr<const CanonicalPath>>& out) {
  bool complete = true;
  for (const auto& root : roots) {
    const auto regions = evaluated_region_references(eval, document, root, eval.quality);
    if (!regions) { complete = false; continue; }
    out.insert(out.end(), regions->begin(), regions->end());
  }
  return complete;
}

}  // namespace

std::vector<Uuid> curvature_roots(const Document& document, const std::vector<Uuid>& list, const Uuid& self) {
  std::vector<Uuid> result;
  for (const auto& id : list) {
    if (id == self || !document.object_of(id) || !document.transform_of(id)) continue;
    const bool covered = std::ranges::any_of(list, [&](const Uuid& other) {
      return other != id && other != self && descends_from(document, id, other);
    });
    if (!covered && std::ranges::find(result, id) == result.end()) result.push_back(id);
  }
  return result;
}

std::shared_ptr<const PreparedCurvatureField> PreparedCurvatureField::prepare(
    const EvalContext& eval, const Document& document, const FieldIntent& field,
    AffineTransform owner_to_world, AffineTransform artboard_to_world) {
  const auto sources = curvature_roots(document, field.curvature_sources, field.id);
  if (sources.empty()) {
    eval.warn("Curvature Field: add Sources to analyse");
    return {};
  }
  CurvatureAnalysisInput input;
  input.settings = field.curvature;
  input.quality = eval.quality;
  if (!append_regions(eval, document, sources, input.sources))
    eval.warn("Curvature Field: a source is unavailable or contains a dependency cycle");
  // Capture authored occluders once so source-mode animation only changes a
  // sampling uniform. Other Sources excludes objects already in Sources.
  auto occluders = curvature_roots(document, field.curvature_occluders, field.id);
  std::erase_if(occluders, [&](const Uuid& id) {
    return std::ranges::any_of(sources, [&](const Uuid& source) { return id == source || descends_from(document, id, source); });
  });
  if (!append_regions(eval, document, occluders, input.occluders))
    eval.warn("Curvature Field: an occluder is unavailable or contains a dependency cycle");
  auto analysis = CurvatureAnalysis::analyze(input);
  if (!analysis) {
    eval.warn("Curvature Field: Sources contain no closed regions");
    return {};
  }
  auto result = std::make_shared<PreparedCurvatureField>();
  result->analysis_ = std::move(analysis);
  result->settings_ = field.curvature;
  result->owner_to_world_ = owner_to_world;
  result->artboard_to_world_ = artboard_to_world;
  return result;
}

CurvatureLobes PreparedCurvatureField::lobes_world(Point world) const noexcept {
  return analysis_ ? analysis_->lobes(world, settings_) : CurvatureLobes{};
}

double PreparedCurvatureField::sample(Point owner_point) const noexcept {
  return curvature_influence(lobes_world(transform_point(owner_to_world_, owner_point)));
}

double PreparedCurvatureField::sample_artboard(Point artboard_point) const noexcept {
  return curvature_influence(lobes_world(transform_point(artboard_to_world_, artboard_point)));
}

}  // namespace vecto::core
