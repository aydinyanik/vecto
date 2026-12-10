#include "vecto/core/path_point_binding.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>

namespace vecto::core {

bool has_path_point_bindings(const PathIntent& path) noexcept {
  return std::ranges::any_of(path.contours, [](const auto& contour) {
    return std::ranges::any_of(contour.anchors,
        [](const auto& anchor) { return anchor.binding.has_value(); });
  });
}

bool has_path_point_bindings(const Document& document) noexcept {
  return std::ranges::any_of(document.paths(),
      [](const auto& path) { return has_path_point_bindings(path); });
}

AffineTransform path_point_binding_matrix(const Document& sampled,
    const Uuid& path, const PathPointBinding& binding) noexcept {
  if (!sampled.find_group(binding.controller)) return {};
  const auto owner_world = sampled.world_matrix(path);
  const auto controller_world = sampled.world_matrix(binding.controller);
  const auto owner_inverse = owner_world ? inverse(*owner_world) : std::nullopt;
  if (!owner_inverse || !controller_world) return {};
  return compose(compose(*owner_inverse, *controller_world),
      AffineTransform{1, 0, 0, 1, -binding.bind_position.x, -binding.bind_position.y});
}

void transform_path_anchor(PathAnchorIntent& anchor, AffineTransform matrix) noexcept {
  const auto vector = [matrix](Point p) {
    return Point{matrix.a * p.x + matrix.c * p.y, matrix.b * p.x + matrix.d * p.y};
  };
  const auto position = vector(anchor.position);
  anchor.position = {position.x + matrix.tx, position.y + matrix.ty};
  if (anchor.incoming) anchor.incoming = vector(*anchor.incoming);
  if (anchor.outgoing) anchor.outgoing = vector(*anchor.outgoing);
}

void apply_path_point_bindings(Document& sampled) {
  auto changed = sampled.last_changed_nodes();
  const auto inputs = changed;
  for (const auto& source : sampled.paths()) {
    if (!has_path_point_bindings(source)) continue;
    auto& path = *sampled.mutable_find<PathIntent>(source.id);
    bool invalidated = false;
    for (auto& contour : path.contours) for (auto& anchor : contour.anchors) {
      if (!anchor.binding) continue;
      // Depend on the controller's transform ancestry, including references that
      // have been reparented. Geometry never feeds back into these transforms.
      for (std::optional<Uuid> id = anchor.binding->controller; id; id = sampled.parent_of(*id))
        invalidated |= std::ranges::find(inputs, *id) != inputs.end();
      transform_path_anchor(anchor, path_point_binding_matrix(sampled, path.id, *anchor.binding));
      anchor.binding.reset();
    }
    if (invalidated && std::ranges::find(changed, path.id) == changed.end()) changed.push_back(path.id);
  }
  if (changed != inputs)
    apply_animation_samples(sampled, {}, sampled.mutation_revision(), changed);
}

}  // namespace vecto::core
