#include "vecto/core/editor_core.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/path_commands.hpp"

#include <utility>

namespace vecto::core {
namespace {

bool point_cloud_referenced_by_active_generator(
    const Document& document, const Uuid& id) {
  if (std::ranges::any_of(
          document.generate_modifiers(), [&](const GenerateModifierIntent& generate) {
            return clones_child_sources(generate.kind) &&
                generate.cloner_distribution == ClonerDistribution::point_cloud &&
                generate.cloner_point_cloud_reference == id;
          }))
    return true;
  const auto descendant_or_self = [&](Uuid node, const Uuid& root) {
    while (true) {
      if (node == root) return true;
      const auto parent = document.parent_of(node);
      if (!parent) return false;
      node = *parent;
    }
  };
  return std::ranges::any_of(
      document.generate_modifiers(), [&](const GenerateModifierIntent& generate) {
        if (generate.kind == GenerateModifierKind::point_loom || is_growth_kind(generate.kind))
          return generate.enabled && descendant_or_self(id, generate.id);
        if (!generate.enabled ||
            generate.kind != GenerateModifierKind::connect_nearest)
          return false;
        return !generate.children.empty() && descendant_or_self(id, generate.id);
      });
}

}  // namespace

ActionResult PathCommands::stream_point_id(const Uuid& source, const Uuid& point,
                                           std::uint32_t point_id) {
  if (!editor_.session_.transaction) return {false, "Point ID editing requires an active transaction"};
  if (editor_.session_.document.effective_lock(source, LockScope::transform))
    return {false, "Point source is locked"};
  bool replaced = false;
  if (const auto* cloud = editor_.session_.document.find_point_cloud(source)) {
    auto replacement = *cloud;
    const auto found = std::ranges::find(replacement.points, point, &PointCloudPoint::id);
    if (found == replacement.points.end()) return {false, "Point is unavailable"};
    found->point_id = point_id;
    replaced = editor_.session_.document.replace_point_cloud(source, std::move(replacement));
  } else if (const auto* path = editor_.session_.document.find_path(source)) {
    auto replacement = *path;
    bool found = false;
    for (auto& contour : replacement.contours)
      for (auto& anchor : contour.anchors)
        if (anchor.id == point) { anchor.point_id = point_id; found = true; }
    if (!found) return {false, "Anchor is unavailable"};
    replaced = editor_.session_.document.replace_path(source, std::move(replacement));
  }
  if (!replaced) return {false, "Point ID must be unique within its source"};
  editor_.evaluate();
  return {true, {}};
}

ActionResult PropertyCommands::stream_point_cloud(const Uuid& id,
                                                  PointCloudIntent replacement) {
  if (!editor_.session_.transaction)
    return {false, "Point Cloud streaming requires an active transaction"};
  const auto* current = editor_.session_.document.find_point_cloud(id);
  if (replacement.id != id || !current)
    return {false, "Point Cloud edit target is invalid"};
  if (editor_.session_.document.effective_lock(id, LockScope::transform))
    return {false, "Point Cloud is locked"};
  const bool points_changed = current->points != replacement.points;
  const bool hierarchy_evaluation_changed =
      current->transform != replacement.transform ||
      current->visibility != replacement.visibility ||
      current->enabled != replacement.enabled ||
      current->opacity != replacement.opacity ||
      current->blend_mode != replacement.blend_mode;
  const bool referenced_by_cloner = points_changed &&
      point_cloud_referenced_by_active_generator(editor_.session_.document, id);
  if (!editor_.session_.document.replace_point_cloud(id, std::move(replacement)))
    return {false, "Point Cloud edit failed"};
  if (hierarchy_evaluation_changed || referenced_by_cloner || !editor_.session_.document.find_point_cloud(id)->effectors.empty()) editor_.evaluate();
  return {true, {}};
}

ActionResult PropertyCommands::stream_point_cloud_points(
    const Uuid& id, std::vector<PointCloudPoint> points) {
  if (!editor_.session_.transaction)
    return {false, "Point Cloud streaming requires an active transaction"};
  const auto* current = editor_.session_.document.find_point_cloud(id);
  if (!current) return {false, "Point Cloud edit target is invalid"};
  if (editor_.session_.document.effective_lock(id, LockScope::transform))
    return {false, "Point Cloud is locked"};
  if (points == current->points)
    return {true, {}};
  const bool referenced = point_cloud_referenced_by_active_generator(editor_.session_.document, id);
  if (!editor_.session_.document.replace_point_cloud_points(id, std::move(points)))
    return {false, "Point Cloud point edit failed"};
  if (referenced || !editor_.session_.document.find_point_cloud(id)->effectors.empty()) editor_.evaluate();
  return {true, {}};
}

}  // namespace vecto::core
