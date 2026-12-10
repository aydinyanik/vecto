#include "trail_evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <set>

namespace vecto::core {
namespace {
std::string occurrence(const DrawItem& item) {
  std::string key = item.owner.text() + '/' + item.source.text();
  for (const auto& clone : item.clone_occurrences)
    key += '/' + clone.cloner.text() + '/' + clone.source.text() + '/' + clone.path + '/' + std::to_string(clone.index);
  if (item.generated_instance && item.clone_occurrences.empty()) key += "/instance/" + std::to_string(item.instance_index);
  if (item.loom_strand) key += "/strand/" + std::to_string(*item.loom_strand);
  return key;
}
} // namespace

Point trail_element_endpoint(const PathElement& element) {
  return element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
}

std::string trail_topology_signature(const CanonicalPath& path) {
  std::uint64_t topology = 14695981039346656037ULL;
  for (const auto& element : path.elements) {
    topology ^= static_cast<std::uint8_t>(element.verb);
    topology *= 1099511628211ULL;
  }
  return std::to_string(topology) + '/' + std::to_string(path.elements.size());
}

std::vector<TrailSourcePoint> collect_trail_points(const Document& document,
    const GenerateModifierIntent& generate, AffineTransform world,
    std::span<const DrawItem> inputs, const PointSourceResolver& resolve) {
  std::vector<TrailSourcePoint> result;
  std::set<std::string> identities;
  const auto append = [&](std::string identity, Point position) {
    if (result.size() <= 4096 && std::isfinite(position.x) && std::isfinite(position.y) &&
        identities.insert(identity).second) result.push_back({std::move(identity), position});
  };
  std::set<std::string> represented;
  for (const auto& item : inputs) {
    if (result.size() > 4096) break;
    const auto source = item.source.text().empty() ? item.owner : item.source;
    represented.insert(source.text());
    const auto key = occurrence(item);
    if (generate.trail.trace == TrailTrace::pivot) {
      const auto* transform = document.transform_of(source);
      append(key + "/pivot", transform_point(item.world_matrix, transform ? transform->origin : Point{}));
      continue;
    }
    if (!item.path) continue;
    const auto& path = *item.path;
    // A structural signature breaks unlabelled procedural strands when their
    // topology changes. Authored anchor IDs survive insertion/reordering.
    const auto signature = trail_topology_signature(path);
    for (std::size_t i = 0; i < path.elements.size() && result.size() <= 4096; ++i) {
      const auto& element = path.elements[i];
      if (element.verb == PathVerb::close) continue;
      std::string identity;
      for (const auto& anchor : path.point_anchors)
        if (i >= anchor.first && i < anchor.end) {
          identity = anchor.anchor.text() + '/' + std::to_string(i - anchor.first) + '/' + std::to_string(anchor.end - anchor.first);
          break;
        }
      if (identity.empty()) identity = signature + '/' + std::to_string(i);
      append(key + '/' + identity, transform_point(item.world_matrix, trail_element_endpoint(element)));
    }
  }
  // Point clouds and empty containers need not publish a painted DrawItem.
  // Traversal is restricted to this generator's explicit child subtree.
  const auto source_world = document.world_matrix(generate.id);
  const auto source_inverse = source_world ? inverse(*source_world) : std::nullopt;
  const auto placement = source_inverse ? compose(world, *source_inverse) : AffineTransform{};
  const auto collect = [&](auto&& self, const Uuid& id) -> void {
    if (result.size() > 4096) return;
    if (!document.enabled_of(id).value_or(false) || document.find_field(id) || document.find_effector(id) ||
        document.masks.find(id)) return;
    if (represented.contains(id.text())) return;
    const auto matrix = document.world_matrix(id);
    if (!matrix) return;
    const auto placed = compose(placement, *matrix);
    if (generate.trail.trace == TrailTrace::points && document.point_source(id)) {
      const auto points = resolve ? resolve(id) : nullptr;
      if (points) for (const auto& point : points->points)
        if (point.point_id) append(id.text() + "/point/" + std::to_string(*point.point_id), transform_point(placed, point.position));
      return;
    }
    if (const auto* children = document.children_of(id); children && !children->empty()) {
      for (const auto& child : *children) self(self, child);
    } else if (generate.trail.trace == TrailTrace::pivot) {
      const auto* transform = document.transform_of(id);
      append(id.text() + "/pivot", transform_point(placed, transform ? transform->origin : Point{}));
    } else if (const auto* path = document.find_path(id)) {
      for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors)
        append(id.text() + '/' + anchor.id.text(), transform_point(placed, anchor.position));
    }
  };
  for (const auto& child : generate.children) collect(collect, child);
  return result;
}
} // namespace vecto::core
