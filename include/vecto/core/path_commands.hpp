#pragma once
// Path commands: the Pen tool, anchors and contours, path components and point ids, live corners,
// segment bends, path resizing, conversion to curves and the Shape Builder commit.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/core/spatial.hpp"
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

// Owned by Editor as `paths`; borrows the owning Editor, which outlives it.
class PathCommands final {
 public:
  explicit PathCommands(EditorCore& editor) noexcept : editor_(editor) {}
  PathCommands(const PathCommands&) = delete;
  PathCommands& operator=(const PathCommands&) = delete;
  ActionResult stream_path_segment_bend(const Uuid& path, const Uuid& contour,
                                        const Uuid& segment, double parameter,
                                        Point local_delta,
                                        bool temporarily_break = false);
  [[nodiscard]] std::vector<AnimationPropertyAddress> path_point_animation_addresses(
      bool corners_only) const;
  ActionResult remove_selected_live_corners();
  ActionResult stream_live_corner_radius(double radius,
                                         bool shared_limit = true);
  [[nodiscard]] std::optional<LiveCornerSelection> live_corner_selection(
      bool shared_limit = true) const;
  ActionResult stream_path_components(const std::vector<PathComponentMove>& moves,
                                      bool temporarily_break = false);
  ActionResult stream_point_id(const Uuid& source, const Uuid& point, std::uint32_t point_id);
  ActionResult stream_path_component(const Uuid& path, const Uuid& contour,
                                     const Uuid& anchor, PathComponent component,
                                      Point local_position, bool temporarily_break = false,
                                      bool pull_out = false);  // pull_out: symmetric handles from the point
  ActionResult select_path_component(std::optional<PathComponentRef> component,
                                     SelectionGesture gesture = SelectionGesture::replace);
  ActionResult replace_path_selection(std::vector<PathComponentRef> components);
  ActionResult bind_selected_points_to_nulls();
  [[nodiscard]] bool can_bind_selected_points_to_nulls() const;
  ActionResult edit_path_node(const Uuid& path, const Uuid& contour,
                             const Uuid& anchor, PathNodeAction action);
  // Applies the action to every selected anchor of the primary path as one history step.
  // Anchors where it does not apply are skipped; a subpath reverses once.
  ActionResult edit_selected_path_nodes(PathNodeAction action);
  ActionResult open_path_contour(const Uuid& path, const Uuid& contour);
  ActionResult close_path_contour(const Uuid& path, const Uuid& contour);
  ActionResult insert_path_anchor(const Uuid& path, const Uuid& contour,
                                  const Uuid& segment, double parameter);
  ActionResult close_pen_path();
  ActionResult finish_pen_path();
  ActionResult append_pen_anchor(Point world_position,
                                 std::optional<Point> drag_world = std::nullopt);
  ActionResult continue_pen_path(const Uuid& path, const Uuid& contour,
                                 const Uuid& endpoint);
  ActionResult begin_pen_path(Point world_position,
                              std::optional<Point> drag_world = std::nullopt);
  // keep_point_selection carries the selected points over to the Node tool.
  ActionResult deactivate_pen(bool keep_point_selection = false);
  ActionResult activate_pen();
  ActionResult commit_shape_builder(ShapeBuilderMode mode,
                                    const std::vector<ShapeBuilderRegion>& regions,
                                    std::uint64_t expected_document_revision);
  ActionResult convert_primary_primitive_for_corner_edit(
      const std::vector<PathAnchorOrdinal>& selected_anchors);
  ActionResult convert_selection_to_curves();
  // One curve per glyph, each with its axis on the text baseline.
  ActionResult convert_selection_glyphs_to_curves();
  // 3D Splines (docs/features/splines-3d.md). Turns every selected curve that has
  // 3D on, itself or through a parent, into a 3D Spline in place: same transform,
  // parent and point animation, every point at local Z = 0. Plain shapes become
  // curves first; bound points are baked at the displayed frame. One undo step.
  ActionResult convert_selection_to_spline_3d();
  [[nodiscard]] bool selection_convertible_to_spline_3d() const;
  // Turns every selected 3D Spline into a Path in place by dropping local Z.
  // `discard_depth` confirms losing points that left the plane and Z keys.
  ActionResult flatten_selection_to_paths(bool discard_depth);
  // Places points and handle ends of the primary 3D Spline at local 3D positions
  // during a drag transaction. Smooth and symmetric points keep their handles on
  // one line in 3D. Keyed channels and Auto Key write keys, as Path point drags do.
  ActionResult stream_spline_3d_points(const std::vector<Spline3DPointMove>& moves);
  [[nodiscard]] bool selection_has_spline_3d() const;
  [[nodiscard]] bool selection_flatten_discards_depth() const;
  // Converts non-curve selections, then joins all curves into the last-selected one.
  ActionResult merge_selected_curves();
  // Splits each selected curve into one curve per connected island; holes stay with their shape.
  ActionResult split_selected_curves();
  ActionResult restore_path_shape();
  ActionResult stream_resize_path(Point factors, Point local_anchor);
  [[nodiscard]] bool pen_active() const noexcept;
  [[nodiscard]] const std::optional<PenSession>& pen_session() const noexcept;
 private:
  friend class Editor;
  friend class EditorCore;
  friend class AutomationCommands;  // API-011: the Points bar operation on explicit anchors
  ActionResult edit_path_nodes(const Uuid& path, const std::vector<std::pair<Uuid, Uuid>>& nodes,
                               PathNodeAction action);
  ActionResult begin_spline_3d_contour(const Uuid& spline, Point world_position,
                                       std::optional<Point> drag_world);
  EditorCore& editor_;
};

}  // namespace vecto::core
