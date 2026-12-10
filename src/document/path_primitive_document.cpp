#include "vecto/core/document.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <type_traits>

namespace vecto::core {

bool Document::replace_path_with_primitive(const Uuid& source, PrimitiveIntent replacement) {
  const auto* path = find_path(source);
  if (!path || effective_lock(source, LockScope::transform) ||
      effective_lock(source, LockScope::hierarchy)) return false;
  const auto original = *path;
  {
    auto& value = replacement;
    if (value.id != source || value.parent != original.parent || value.children != original.children ||
        !detail::finite_invertible_transform(value.transform) || !valid_primitive_intent(value) ||
        (value.kind == PrimitiveKind::rectangle && (value.width <= 0 || value.height <= 0))) return false;

    const auto fit_inverse = inverse(affine_from(value.transform));
    if (!fit_inverse) return false;
    auto source_local = original.transform;
    // Sampled transform channels already ignore a stored affine in the shared
    // animation system; retain that same behavior after moving them to a prefix.
    for (const auto& track : base_animation_tracks()) if (track.owner == source &&
        track.enabled && !track.keys.empty()) for (auto channel : kTransformPrefixChannels)
      if (track.property == "transform." + std::string(channel)) source_local.affine.reset();
    const auto prefix = make_transform_prefix(source_local);
    value.transform.animation_space = original.transform.animation_space;
    value.transform.prefixes = original.transform.prefixes;
    value.transform.prefixes.push_back(prefix);
    value.transform.spatial = original.transform.spatial;
    if (!valid_transform_prefixes(value.transform)) return false;

    // Children continue to inhabit the old curve space, including animated
    // children. Their authored channels and track addresses do not change.
    std::vector<std::pair<Uuid, TransformIntent>> children;
    for (const auto& child : original.children) {
      const auto* transform = transform_of(child);
      if (!transform) return false;
      auto next = *transform;
      AffineTransform space;
      if (next.animation_space) {
        const auto& m = *next.animation_space;
        space = {m[0], m[1], m[2], m[3], m[4], m[5]};
      }
      const auto m = compose(*fit_inverse, space);
      next.animation_space = {m.a, m.b, m.c, m.d, m.tx, m.ty};
      if (!detail::finite_invertible_transform(next)) return false;
      children.emplace_back(child, std::move(next));
    }
    for (auto& [child, transform] : children) *mutable_transform(child) = std::move(transform);
    auto& tracks = mutable_animation_tracks();
    // Point keys describe the topology being replaced; undo restores them.
    std::erase_if(tracks, [&](const auto& track) {
      return track.owner == source && track.property.starts_with("path.");
    });
    for (auto& track : tracks) if (track.owner == source)
      for (auto channel : kTransformPrefixChannels)
        if (track.property == "transform." + std::string(channel)) {
          track.property = transform_prefix_property(prefix.id, channel);
          break;
        }
    erase_where(paths_, [&](const auto& item) { return item.id == source; });
    append(primitives_, std::move(value));
    auto affected = original.children;
    affected.push_back(source);
    mark_changed(std::move(affected), true);
    return true;
  }
}

}  // namespace vecto::core
