#pragma once
// 3D Spline family: curves with X, Y and Z (docs/features/splines-3d.md), reached
// as `document.splines_3d`. Helpers that need the full types live in spline_3d.hpp.

#include "vecto/core/document_value_types.hpp"

#include <vector>

namespace vecto::core {

class Document;
struct HierarchyTarget;
struct PathContourIntent;
struct PathIntent;
struct Spline3DIntent;
struct TransformIntent;

class Spline3DFamily final {
public:
  explicit Spline3DFamily(Document& document) noexcept : document_(document) {}
  Spline3DFamily(const Spline3DFamily&) = delete;
  Spline3DFamily& operator=(const Spline3DFamily&) = delete;

  [[nodiscard]] const std::vector<Spline3DIntent>& all() const noexcept;
  [[nodiscard]] const Spline3DIntent* find(const Uuid&) const noexcept;

  // Adds a 3D Spline at `target` with every point at local Z = 0. Empty for an
  // invalid curve, a locked target or a parent that is not a Group.
  [[nodiscard]] Uuid create(const HierarchyTarget&, const TransformIntent&,
                            std::vector<PathContourIntent> contours);

  // Replaces the whole spline: its flattened curve and its local Z values. The
  // hierarchy stays as it is, and point tracks must still find their anchors.
  [[nodiscard]] bool replace(Spline3DIntent) noexcept;

  // Replaces only the flattened curve, as 2D point editing produces it. Local Z
  // follows the anchors by id; an anchor inserted on a segment takes the curve's Z there.
  [[nodiscard]] bool replace_curve(const Uuid&, PathIntent) noexcept;

  // Turns Path `id` into a 3D Spline in place: same id, name, hierarchy,
  // transform and point tracks, every point at local Z = 0. False for a Path
  // with children, a parent that is not a Group, or a bound point.
  [[nodiscard]] bool convert_path(const Uuid& id) noexcept;

  // Turns 3D Spline `id` back into a Path in place by dropping local Z and its
  // Z point tracks. A spline that never had a stroke or fill gets the default stroke.
  [[nodiscard]] bool flatten(const Uuid& id) noexcept;

  // Document validation: every spline is valid, childless and under a Group or an artboard.
  [[nodiscard]] bool valid() const noexcept;

private:
  friend class Document;
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
