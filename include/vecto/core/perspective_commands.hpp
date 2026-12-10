#pragma once
// Perspective commands: perspective grids, planes and assemblies, the drawing plane and its mapping, and
// the perspective guide display settings.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/timeline_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `perspective`; borrows the owning Editor, which outlives it.
class PerspectiveCommands final {
 public:
  explicit PerspectiveCommands(EditorCore& editor) noexcept : editor_(editor) {}
  PerspectiveCommands(const PerspectiveCommands&) = delete;
  PerspectiveCommands& operator=(const PerspectiveCommands&) = delete;
  void set_perspective_grid_size(double value) noexcept;
  void set_perspective_guide_extent(double value) noexcept;
  [[nodiscard]] double perspective_grid_size() const noexcept;
  void set_perspective_guide_height(double value) noexcept;
  [[nodiscard]] double perspective_guide_height() const noexcept;
  [[nodiscard]] double perspective_guide_extent() const noexcept;
  void set_perspective_guides_visible(bool visible) noexcept;
  [[nodiscard]] bool perspective_guides_visible() const noexcept;
  [[nodiscard]] std::optional<Point> drawing_local_point(Point world) const;
  [[nodiscard]] std::optional<AffineTransform> drawing_parent_world() const;
  [[nodiscard]] std::optional<HierarchyTarget> drawing_target() const;
  // drawing_local_point for `target` after a tool prepared it in the authored document
  // (a Drawing Layer cel may be new and not yet evaluated).
  [[nodiscard]] std::optional<Point> target_local_point(const HierarchyTarget& target, Point world) const;
  [[nodiscard]] std::optional<Point> drawing_source_to_world(Point source_world) const;
  [[nodiscard]] std::optional<Point> drawing_world_to_source(Point world) const;
  [[nodiscard]] bool perspective_plane_available(const Uuid& plane) const;
  [[nodiscard]] std::optional<Uuid> drawing_plane() const;
  ActionResult set_drawing_plane(std::optional<Uuid> plane);
  ActionResult create_perspective_assembly(CreationMode mode = CreationMode::normal);
  ActionResult create_perspective_plane(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_perspective_grid(CreationMode mode = CreationMode::normal);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
