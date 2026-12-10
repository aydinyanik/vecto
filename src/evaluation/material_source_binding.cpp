#include "vecto/core/evaluator.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/particle_output.hpp"

#include <algorithm>
#include <utility>
#include <vector>

// Binds referenced geometry to SDF and Curvature fills after the scene is evaluated:
// the SDF Source, or a Curvature Fill's Source (empty: Self) and proximity Occluders.
namespace vecto::core {

void bind_sdf_material_sources(
    const Document& document, EvaluatedScene& scene,
    std::optional<EvaluationWarning>* warning) {
  const auto belongs_to = [&](const Uuid& candidate, const Uuid& source) {
    std::optional<Uuid> cursor{candidate};
    while (cursor) {
      if (*cursor == source) return true;
      cursor = document.parent_of(*cursor);
    }
    return false;
  };
  const auto append_unique = [](std::vector<EvaluatedSdfSource>& values,
                                std::shared_ptr<const CanonicalPath> path,
                                AffineTransform transform, bool occluder) {
    if (!path || std::ranges::any_of(values, [&](const EvaluatedSdfSource& value) {
          return value.path == path && value.source_to_local == transform && value.occluder == occluder;
        })) return;
    values.push_back({std::move(path), transform, occluder});
  };
  // The SDF Source, a Curvature Fill's Source (empty: Self) and Occluders, or a
  // Thickness Fill's Source (empty: Self).
  const auto references = [](const FillMaterialIntent& material) {
    std::vector<std::pair<Uuid, bool>> result;
    if (material.type != FillMaterialType::sdf_gradient && material.type != FillMaterialType::curvature &&
        material.type != FillMaterialType::thickness) return result;
    const auto& source = material.type == FillMaterialType::curvature   ? material.curvature_source
                         : material.type == FillMaterialType::thickness ? material.thickness_source
                                                                        : material.sdf_source;
    if (source) result.emplace_back(*source, false);
    if (material.type == FillMaterialType::curvature)
      for (const auto& occluder : material.curvature_occluders) result.emplace_back(occluder, true);
    return result;
  };
  for (auto& target : scene.items) {
    const auto bind = [&](auto& appearance, AffineTransform painted_world) {
      appearance.sdf_sources.clear();
      const auto roots = references(appearance.material);
      if (roots.empty()) return;
      const auto painted_inverse = inverse(painted_world);
      if (!painted_inverse) {
        if (warning && !*warning)
          *warning = EvaluationWarning{target.owner,
              "SDF source cannot be mapped into a non-invertible target", false};
        return;
      }
      for (const auto& [source, occluder] : roots) {
        const auto before = appearance.sdf_sources.size();
        for (const auto& candidate : scene.items) {
          const Uuid identity = candidate.source.text().empty()
              ? candidate.owner : candidate.source;
          if (!belongs_to(identity, source) &&
              !belongs_to(candidate.owner, source)) continue;
          if (const auto& batch = candidate.particle_batch) { // each particle member is a source
            for (const auto& m : batch->instances) for (const auto& t : *batch->templates[m.template_index].artwork)
              append_unique(appearance.sdf_sources, t.path, compose(*painted_inverse, compose(m.placement, t.world_matrix)), occluder);
          } else append_unique(appearance.sdf_sources, candidate.path,
                               compose(*painted_inverse, candidate.world_matrix), occluder);
        }
        if (appearance.sdf_sources.size() == before) {
          for (const auto& candidate : scene.items) {
            for (const auto& layer : candidate.appearance_layers) {
              if (!belongs_to(layer.source, source)) continue;
              append_unique(appearance.sdf_sources, layer.path,
                  compose(*painted_inverse,
                          compose(candidate.world_matrix, layer.replay_transform)), occluder);
            }
          }
        }
        if (appearance.sdf_sources.size() == before && !occluder && warning && !*warning)
          *warning = EvaluationWarning{target.owner,
              "SDF source has no evaluated geometry", false};
      }
    };
    const auto needs_binding = [&](const auto& entry) {
      return !entry.sdf_sources.empty() || !references(entry.material).empty();
    };
    if (std::ranges::any_of(target.appearance_program.view(), needs_binding))
      for (auto& entry : target.appearance_program) bind(entry, target.world_matrix);
    if (std::ranges::any_of(target.style_program.view(), [&](const auto& style) {
          return std::ranges::any_of(style.entries.view(),needs_binding);
        })) for (auto& style : target.style_program)
      if (std::ranges::any_of(style.entries.view(),needs_binding))
        for (auto& entry : style.entries) bind(entry, target.world_matrix);
    if (std::ranges::any_of(target.appearance_layers.view(),needs_binding)) for (auto& layer : target.appearance_layers)
      bind(layer, compose(target.world_matrix, layer.replay_transform));
  }
}

}  // namespace vecto::core
