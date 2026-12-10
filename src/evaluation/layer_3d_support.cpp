#include "vecto/core/layer_3d_scene.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/reference_animation.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
Layer3DSupportReport inspect_layer_3d_support(const Document& document) {
  Layer3DSupportReport report;
  report.document_generation = document.mutation_revision();
  report.authored_layer_count = document.layers_3d.all().size();
  report.multiple = report.authored_layer_count > 1;
  const auto offend = [&](const Uuid& owner) {
    if (std::ranges::find(report.offending_owners, owner) == report.offending_owners.end())
      report.offending_owners.push_back(owner);
  };
  for (const auto& layer : document.layers_3d.all()) {
    if (const auto parent = document.parent_of(layer.owner); parent && enclosing_layer_3d(document, *parent)) {
      report.nested = true;
    }
  }
  const auto inspect_owners = [&](const auto& intents) {
    for (const auto& intent : intents)
      if (!enclosing_layer_3d(document, intent.owner)) {
        report.unowned_participants = true;
        offend(intent.owner);
      }
  };
  inspect_owners(document.solids.solids());
  inspect_owners(document.planes.planes());
  inspect_owners(document.area_lights.area_lights());

  std::ranges::sort(report.offending_owners, {}, [](const auto& owner) { return owner.text(); });
  return report;
}
}  // namespace vecto::core
