#pragma once
// Camera commands: cameras and the output camera, camera navigation, spatial moves and Alembic references.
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

// Owned by Editor as `cameras`; borrows the owning Editor, which outlives it.
class CameraCommands final {
 public:
  explicit CameraCommands(EditorCore& editor) noexcept : editor_(editor) {}
  CameraCommands(const CameraCommands&) = delete;
  CameraCommands& operator=(const CameraCommands&) = delete;
  // Absolute artboard-space displacement from the gesture-start sampled pose.
  ActionResult stream_spatial_move(SpatialPoint board_delta);
  // Absolute artboard-space rotation or scale (`linear`, its translation ignored) about
  // `pivot`, applied to the gesture-start sampled pose of each captured root. Writes Position,
  // Rotation and Scale channels (X, Y and Z) through the ordinary property path, so active
  // tracks and Auto Key key them. A turn takes the nearest Euler angles; a scale keeps Rotation and
  // takes each local axis's new length (no shear).
  ActionResult stream_spatial_transform(SpatialPoint pivot, const SpatialMatrix& linear);
  ActionResult stream_camera_navigation(const CameraView& view);
  ActionResult begin_camera_navigation(const Uuid& camera);
  ActionResult make_output_camera(std::optional<Uuid> camera);
  ActionResult restore_alembic_source(const Uuid&, std::shared_ptr<const AlembicSource>);
  ActionResult replace_alembic(const Uuid&, AlembicReferenceIntent);
  ActionResult place_alembic(AlembicReferenceIntent, CreationMode = CreationMode::normal);
  ActionResult create_camera(CreationMode mode = CreationMode::selection_aware);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
