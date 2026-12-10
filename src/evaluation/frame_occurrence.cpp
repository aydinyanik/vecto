#include "vecto/core/frame_occurrence.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/layer_3d_scene.hpp"

namespace vecto::core {
std::size_t Layer3DKeyHash::operator()(const Layer3DKey& key) const noexcept {
  auto hash = SolidFrameOccurrenceHash{}(key.occurrence);
  for (const auto id : {key.artboard, key.owner})
    hash ^= id.handle() + std::size_t{0x9e3779b9u} + (hash << 6) + (hash >> 2);
  return hash;
}
std::size_t Layer3DParticipantIdHash::operator()(const Layer3DParticipantId& id) const noexcept {
  return SolidFrameOccurrenceHash{}(id.occurrence) ^
      (std::size_t(id.intent_owner.handle()) << 1) ^ static_cast<std::size_t>(id.kind);
}
std::size_t Layer3DRegionKeyHash::operator()(const Layer3DRegionKey& key) const noexcept {
  auto hash = static_cast<std::size_t>(key.kind);
  const auto mix = [&](std::size_t value) { hash ^= value + 0x9e3779b9u + (hash << 6) + (hash >> 2); };
  for (const auto& participant : key.participants) mix(Layer3DParticipantIdHash{}(participant));
  for (const auto& scope : key.scopes) {
    mix(scope.owner.handle()); mix(SolidFrameOccurrenceHash{}(scope.occurrence)); mix(scope.filter_layer);
  }
  return hash;
}
SolidFrameOccurrence make_frame_occurrence(Uuid solid_owner, const DrawItem& item) {
  return make_frame_occurrence(solid_owner, item.owner, item.source, item.instance_source_root,
                               item.instance_index, item.member_index, item.generated_instance,
                                item.clone_occurrences, item.expansion_path);
}
void prepend_occurrence_expansion(DrawItem& item, const OccurrenceExpansion& edge) {
  item.expansion_path.insert(item.expansion_path.begin(), edge);
  for (auto& scope : item.composite_scopes) {
    if (scope.occurrence.owner.empty()) scope.occurrence.owner = scope.object;
    scope.occurrence.expansion_path.insert(scope.occurrence.expansion_path.begin(), edge);
  }
}

SolidFrameOccurrence make_frame_occurrence(
    Uuid solid_owner, Uuid owner, Uuid source, Uuid source_root,
    std::uint32_t instance, std::uint32_t member, bool generated,
    std::span<const CloneOccurrence> clones, std::span<const OccurrenceExpansion> expansion_path) {
  SolidFrameOccurrence result{solid_owner, owner, source, source_root, instance, generated ? 0 : member, {}};
  result.clones.reserve(clones.size());
  for (const auto& clone : clones) result.clones.push_back({clone.cloner, clone.source, clone.index});
  result.expansion_path.assign(expansion_path.begin(), expansion_path.end());
  if (!expansion_path.empty()) {
    result.source = source.empty() ? owner : source;
    result.owner = expansion_path.front().owner;
    result.source_root = expansion_path.front().source_root;
    result.instance = expansion_path.front().kind == OccurrenceExpansionKind::generated_slot ? expansion_path.front().index : 0;
    result.clones.clear();
    for (auto edge = expansion_path.rbegin(); edge != expansion_path.rend(); ++edge)
      if (edge->kind == OccurrenceExpansionKind::generated_slot)
        result.clones.push_back({edge->owner, edge->source_root, edge->index});
  }
  return result;
}

std::size_t SolidFrameOccurrenceHash::operator()(const SolidFrameOccurrence& occurrence) const noexcept {
  std::size_t result = occurrence.solid_owner.handle();
  const auto mix = [&](std::uint32_t value) {
    result ^= std::size_t(value) + 0x9e3779b9u + (result << 6) + (result >> 2);
  };
  for (const auto value : {occurrence.owner.handle(), occurrence.source.handle(), occurrence.source_root.handle(),
                           occurrence.instance, occurrence.member}) mix(value);
  for (const auto& clone : occurrence.clones) {
    mix(clone.owner.handle());
    mix(clone.source.handle());
    mix(clone.instance);
  }
  for (const auto& edge : occurrence.expansion_path) {
    mix(static_cast<std::uint32_t>(edge.kind));
    mix(edge.owner.handle()); mix(edge.source_root.handle()); mix(edge.index);
  }
  return result;
}
}  // namespace vecto::core
