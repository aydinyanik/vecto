#include "vecto/core/alembic_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <unordered_set>

namespace vecto::core {
const AlembicProxy* alembic_ancestor(const Document& document, const Uuid& id) noexcept {
  for (auto node = std::optional{id}; node; node = document.parent_of(*node))
    if (const auto* group = document.find_group(*node); group && group->alembic_proxy) return &*group->alembic_proxy;
  return nullptr;
}
void sample_alembic_references(Document& document, double frame) {
  std::unordered_map<Uuid, std::string> diagnostics;
  for (const auto& stored : document.groups()) {
    if (!stored.alembic_proxy) continue;
    auto& value = *document.mutable_find<GroupIntent>(stored.id);
    auto& proxy = *value.alembic_proxy;
    const auto diagnose = [&](std::string message) {
      if (!message.empty()) diagnostics.insert_or_assign(value.id, std::move(message));
    };
    const auto* reference = document.find_group(proxy.reference);
    const auto* board = document.owning_artboard(value.id);
    if (!reference || !reference->alembic || !board) continue;
    if (!reference->enabled) { diagnose("Alembic reference disabled: holding the accepted pose"); continue; }
    const auto& source = reference->alembic->source;
    if (!source) { diagnose("Alembic source unavailable: holding the saved pose; Reload or Relink"); continue; }
    const auto found = std::ranges::find(source->nodes, proxy.path, &AlembicSourceNode::path);
    if (found == source->nodes.end() || found->schema != proxy.schema) {
      diagnose("Alembic path is missing or its schema changed: holding the saved pose"); continue;
    }
    const double time = std::clamp(source->start_seconds + frame / document.timeline(board->id).fps,
                                   source->start_seconds, source->end_seconds);
    auto pose = sample_alembic_pose(*source, static_cast<std::size_t>(found - source->nodes.begin()), time);
    diagnose(std::move(pose.diagnostic));
    // A nonrigid camera cannot be represented by the native projection contract.
    // Hold its persisted pose and expose the diagnostic instead of an approximation.
    if (proxy.schema == AlembicSchema::camera && (!rigid(SpatialMatrix{pose.matrix}) || !valid_camera(pose.lens))) continue;
    proxy.held_matrix = pose.matrix;
    proxy.held_visible = pose.visible;
    if (proxy.schema == AlembicSchema::camera) value.camera = pose.lens;
  }
  if (!diagnostics.empty() || !document.frame_state_.get().alembic_diagnostics.empty())
    document.frame_state_.write().alembic_diagnostics = std::move(diagnostics);
}
void retain_alembic_poses(Document& save_copy, const Document& displayed) {
  for (const auto& value : save_copy.groups()) if (value.alembic_proxy) {
    const auto* sampled = displayed.find_group(value.id);
    if (sampled && sampled->alembic_proxy) {
      auto& copy = *save_copy.mutable_find<GroupIntent>(value.id);
      copy.alembic_proxy->held_matrix = sampled->alembic_proxy->held_matrix;
      copy.alembic_proxy->held_visible = sampled->alembic_proxy->held_visible;
      copy.camera = sampled->camera;
    }
  }
}
bool valid_alembic_references(const Document& document) noexcept {
  std::unordered_set<std::string> bindings;
  for (const auto& group : document.groups()) {
    if (group.alembic) {
      for (auto parent = group.parent; parent; parent = document.parent_of(*parent))
        if (document.find_generate_modifier(*parent)) return false;
      if (group.alembic->locator.empty() || group.alembic->fingerprint.empty() ||
          group.camera || group.alembic_proxy || group.layout || group.filter_layer ||
          group.perspective || group.composition || group.recording || group.editorial ||
          group.drawing_sheet || group.bone || group.pattern || !group.transform.spatial.enabled) return false;
      if (group.alembic->source && group.alembic->source->fingerprint != group.alembic->fingerprint) return false;
    }
    if (group.alembic_proxy) {
      const auto& proxy = *group.alembic_proxy;
      const auto* root = document.find_group(proxy.reference);
      const bool camera = proxy.schema == AlembicSchema::camera;
      TransformIntent identity; identity.spatial.enabled = true;
      if (!root || !root->alembic || proxy.schema == AlembicSchema::other || bool(group.camera) != camera ||
          group.transform != identity || group.layout || group.filter_layer || group.perspective || group.composition ||
          group.recording || group.editorial || group.drawing_sheet || group.bone || group.pattern ||
          proxy.path.empty() || proxy.path.front() != '/' || !group.parent ||
          !std::ranges::all_of(proxy.held_matrix, [](double v) { return std::isfinite(v); }) ||
          proxy.held_matrix[12] != 0 || proxy.held_matrix[13] != 0 || proxy.held_matrix[14] != 0 || proxy.held_matrix[15] != 1 ||
          (camera && !rigid(SpatialMatrix{proxy.held_matrix})) ||
          !bindings.insert(proxy.reference.text() + ':' + proxy.path + ':' + std::to_string(int(proxy.schema))).second) return false;
      for (auto parent = group.parent; parent != proxy.reference;) {
        const auto* ancestor = parent ? document.find_group(*parent) : nullptr;
        if (!ancestor || !ancestor->alembic_proxy || ancestor->alembic_proxy->reference != proxy.reference ||
            ancestor->alembic_proxy->schema != AlembicSchema::xform) return false;
        parent = ancestor->parent;
      }
    }
  }
  return true;
}
} // namespace vecto::core
