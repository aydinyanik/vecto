#include "vecto/core/automation_paths.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spline_3d.hpp"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

// API-011: a side-effect free describe of Curves and of a Shape Builder plan over explicit IDs
// (docs/slices/API-011-paths.md). Edits are in automation_path_edits.cpp.
namespace vecto::core {
namespace {
using Nodes = std::unordered_map<std::string_view, Uuid>;
Nodes node_index(const Document& document) {
  Nodes nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
// Resolves unique existing targets; any unknown or repeated one refuses the whole call.
std::optional<LifecycleRefusal> resolve(const Document& document, std::span<const std::string> targets, std::size_t limit,
                                        std::vector<Uuid>& ids, std::vector<PropertyTargetRefusal>& refused) {
  if (targets.empty() || targets.size() > limit)
    return LifecycleRefusal{"limit_exceeded", "Name 1 to " + std::to_string(limit) + " targets"};
  const auto nodes = node_index(document);
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { refused.push_back({text, {}, "duplicate"}); continue; }
    ids.push_back(found->second);
  }
  if (!refused.empty()) return LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
  return std::nullopt;
}
}  // namespace

PathDescribeResult AutomationCommands::describe_paths(std::span<const std::string> targets, PathSpace space) const {
  PathDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  std::vector<Uuid> ids;
  if ((result.refusal = resolve(session.document, targets, kPathTargets, ids, result.refused))) return result;
  // The displayed pose of the latest adopted frame: never waits for a pending evaluation.
  const auto& shown = editor_.session.displayed_document();
  std::size_t budget = kPathDescribedAnchors;
  for (const auto& id : ids) {
    PathDescription entry;
    entry.id = id;
    // A Path, or a 3D Spline's flattened curve with its local Z beside it.
    const auto* path = find_curve(shown, id);
    const auto* spline = shown.splines_3d.find(id);
    if (!path) {
      path = find_curve(session.document, id);
      spline = session.document.splines_3d.find(id);
    }
    entry.curve = path != nullptr;
    entry.spline_3d = path != nullptr && spline != nullptr;
    if (!path) { result.targets.push_back(std::move(entry)); continue; }
    entry.even_odd = path->even_odd;
    entry.world_matrix = shown.world_matrix(id).value_or(session.document.world_matrix(id).value_or(AffineTransform{}));
    const auto to_space = [&](Point local) {
      return space == PathSpace::world ? transform_point(entry.world_matrix, local) : local;
    };
    std::unordered_set<std::string_view> keyed;
    for (const auto& track : session.document.container_animation_tracks())
      if (track.owner == id && track.property.starts_with(kPathPointAnimationPrefix) &&
          track.property.size() >= kPathPointAnimationPrefix.size() + 36)
        keyed.insert(std::string_view(track.property).substr(kPathPointAnimationPrefix.size(), 36));
    for (const auto& contour : path->contours) {
      entry.anchor_count += contour.anchors.size();
      if (budget == 0) { entry.truncated = true; continue; }
      PathContourDescription item{contour.id, contour.closed, contour.segments, {}};
      for (const auto& anchor : contour.anchors) {
        if (budget == 0) { entry.truncated = true; break; }
        --budget;
        PathAnchorDescription described;
        described.anchor = anchor;
        described.keyed = keyed.contains(anchor.id.text());
        described.anchor.position = to_space(anchor.position);
        if (anchor.incoming) described.in = to_space(Point{anchor.position.x + anchor.incoming->x, anchor.position.y + anchor.incoming->y});
        if (anchor.outgoing) described.out = to_space(Point{anchor.position.x + anchor.outgoing->x, anchor.position.y + anchor.outgoing->y});
        if (entry.spline_3d) {
          // A handle that only leaves the anchor along Z has no flat vector, yet it is a handle.
          const auto depth = spline_3d_depth(*spline, anchor.id);
          const auto ends = spline_3d_anchor_points(*spline, anchor);
          described.z = ends.position.z;
          if (anchor.incoming || depth.incoming != 0.0) {
            described.in = to_space(Point{ends.incoming.x, ends.incoming.y});
            described.in_z = ends.incoming.z;
          }
          if (anchor.outgoing || depth.outgoing != 0.0) {
            described.out = to_space(Point{ends.outgoing.x, ends.outgoing.y});
            described.out_z = ends.outgoing.z;
          }
        }
        item.anchors.push_back(std::move(described));
      }
      entry.contours.push_back(std::move(item));
    }
    if (session.selection.primary == id)
      for (const auto& component : session.path_components)
        if (component.owner == id) entry.selected.push_back(component);
    result.targets.push_back(std::move(entry));
  }
  return result;
}

PathRegionsResult AutomationCommands::shape_builder_regions(std::span<const std::string> sources,
                                                            const EvaluatedScene& scene) const {
  PathRegionsResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  std::vector<Uuid> ids;
  if ((result.refusal = resolve(session.document, sources, kMaxShapeBuilderOperands, ids, result.refused))) return result;
  const auto prepared = prepare_shape_builder(session.document, scene, ids);
  if (!prepared.plan) { result.refusal = LifecycleRefusal{"operation_failed", prepared.message}; return result; }
  result.revision = prepared.plan->document_revision;
  result.primary = prepared.plan->primary;
  result.sources = prepared.plan->selection;
  for (const auto& region : prepared.plan->regions)
    result.regions.push_back({region.key, region.geometry ? region.geometry->bounds : Rect{}});
  return result;
}

}  // namespace vecto::core
