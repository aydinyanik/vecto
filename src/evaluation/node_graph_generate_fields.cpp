#include "node_graph_generate_fields.hpp"

#include "vecto/core/rect_geometry.hpp"

#include <cstdint>
#include <optional>
#include <utility>

namespace vecto::core {

GraphGenerateFields::GraphGenerateFields(const GenerateModifierIntent& intent, const std::vector<CanonicalPath>& paths,
                                         const GraphGeometry& input, const GraphDeformerFields* fields)
    : source_(intent) {
  if (!fields) return;
  placement_ = fields->placement();
  if (!placement_.eval || !placement_.document || !placement_.layers) return;
  intent_ = intent;
  intent_.field_assignments = *placement_.layers;
  sampled_ = intent_;
  // Members numbered as a scene Generate modifier numbers its items (field_sample_index).
  std::vector<FieldSampleIndex> members;
  members.reserve(paths.size());
  const auto count = static_cast<std::uint32_t>(input.members.size());
  for (std::size_t i = 0; i < paths.size() && i < input.members.size(); ++i) {
    const auto& member = input.members[i];
    members.push_back(member.count > 1 ? FieldSampleIndex{member.index, member.count}
                                       : FieldSampleIndex{static_cast<std::uint32_t>(i), count});
  }
  // Whole Object layers read once at the centre of the whole input, as in the scene.
  std::optional<Rect> bounds;
  for (const auto& path : paths) bounds = bounds ? united(*bounds, path.bounds) : path.bounds;
  if (bounds) whole_object_ = {bounds->x + bounds->width * 0.5, bounds->y + bounds->height * 0.5};
  sampling_ = std::make_unique<GenerateFieldSampling>(intent_, paths, std::move(members), whole_object_);
}

bool GraphGenerateFields::bind(geometry::GenerateEvaluationContext& context, std::string& error) {
  if (!sampling_) return true;
  // Graph geometry is in its owner's space; the Fields are placed in that owner's document.
  const auto world_to_owner = inverse(placement_.owner_world);
  if (!world_to_owner) {
    error = "The graph's object transform cannot be inverted.";
    return false;
  }
  if (!sampling_->bind(*placement_.eval, *placement_.document, *world_to_owner, context)) {
    error = "Modifier Field stack could not be prepared; native source bypass is active.";
    return false;
  }
  sampled_ = sampling_->sampled_intent(whole_object_);
  return true;
}

}  // namespace vecto::core
