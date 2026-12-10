#pragma once
// Model-level queries over evaluated 3D solids, shared by the path-tracer gather and
// editor commands. Solid-source geometry is disposable and cached by evaluated identity.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/spatial.hpp"

#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <span>

namespace vecto::core {
struct CanonicalPath;
struct DrawItem;
struct EvaluatedScene;
struct SolidIntent;

// Owned by the consuming editor/canvas; immutable path and layout-clip identities
// keep unchanged output reusable across frames. Entries and retained elements are bounded.
class SolidSourceCache final {
 public:
  [[nodiscard]] std::shared_ptr<const CanonicalPath> path(const DrawItem&);
 private:
  struct Entry final {
    std::shared_ptr<const CanonicalPath> source, clip, visible;
    std::optional<Rect> rectangle;
    std::size_t elements{};
  };
  std::list<Entry> entries_;
  std::size_t elements_{};
};

struct EvaluatedSolidFill final {
  std::shared_ptr<const CanonicalPath> path;
  Color color;
};
// Shared qualification for commands and gather, including enabled evaluated paint,
// layout clipping and nonempty filled area. Never changes the published DrawItem.
[[nodiscard]] std::optional<EvaluatedSolidFill> evaluated_solid_fill(const DrawItem&, SolidSourceCache&);
struct EvaluatedSolidOutput final {
  std::optional<Color> color;
  bool particles{};
};
// The first qualifying item that would inherit a tag on owner, using item_solid's
// source-first nearest-ancestor rule (replacement generators keep their own identity).
[[nodiscard]] EvaluatedSolidOutput evaluated_solid_output(const Document&, const EvaluatedScene&,
                                                         const Uuid& owner, SolidSourceCache&);

// The solid an evaluated item belongs to: the nearest solid-tagged ancestor-or-self of
// the object that generated it (`item.source`, set for Cloner and generator
// instances), else of its owner. A solid on a Group or generator applies to every
// filled item it outputs.
[[nodiscard]] const SolidIntent* item_solid(const Document&, const DrawItem&) noexcept;
// Cheap paint/path preflight; evaluated_solid_fill also resolves clips and filled area.
[[nodiscard]] bool traced_solid_fill(const DrawItem&) noexcept;
// Workspace (flat) points of the owner's subtree -> artboard spatial, exactly as the
// 2.5D card projects them (spatial_scene.cpp project_spatial_scene).
[[nodiscard]] std::optional<SpatialMatrix> flat_to_spatial(const Document&, const Uuid& owner);
// Conservative solid-local depth range [front, back] (z toward the camera is negative):
// the solid never leaves its outline in x/y. Forward rests on z = 0 and Both centres
// on it: an extrusion (bevelled or not) spans its depth, an inflated pillow its
// inflate amount on each side it grows. Exact unless bevel bands meet before the
// plateau, which only thins the solid (vecto_solid_geometry builds the exact range).
struct SolidDepthRange final { double front{}, back{}; };
[[nodiscard]] SolidDepthRange solid_depth_range(const SolidIntent&) noexcept;
// Depth range of one evaluated solid fill (its path and solid); nullopt skips the item.
using SolidDepthResolver = std::function<std::optional<SolidDepthRange>(const CanonicalPath&, const SolidIntent&)>;

// Axis-aligned box in artboard spatial coordinates (x right, y down, z away from the
// default camera).
struct SpatialBox final {
  SpatialPoint minimum, maximum;
  friend bool operator==(const SpatialBox&, const SpatialBox&) = default;
};
// Box of the evaluated solids on `artboard` whose solid owner is listed in `owners`
// (every solid when empty); nullopt when there is none. Depth comes from `depth`
// (solid_depth_range, conservative, when empty).
[[nodiscard]] std::optional<SpatialBox> solid_scene_bounds(const EvaluatedScene&, const Document& sampled,
    const Uuid& artboard, std::span<const Uuid> owners = {}, const SolidDepthResolver& depth = {});
}  // namespace vecto::core
