#pragma once
// Camera gizmos of the 3-D view (product_canvas_spatial_viewport.cpp). Every camera of a board that
// the canvas is not looking through draws a wireframe marker where it stands: a compact body (a box
// behind the lens, a lens hood that flares forward, a carry handle on top that shows which way is
// up) and its field of view, lines from the lens to the corners of its frame and the frame itself.
// The frame sits at the depth where the camera images one board pixel per pixel, so a card placed
// there fills the frame at its own size; the frustum's opening shows the horizontal and vertical
// angles of view. A dashed focus plane marks the camera's focus distance, labelled with it, with the
// frustum continued dashed to it when it lies beyond the frame, and a crosshair at its centre. The
// output camera follows the frame's evaluated pose (a Solved Camera included). A click on a gizmo
// selects its camera; a selected camera shows a white handle at the crosshair that drags its focus
// distance along the lens axis (camera.focus_distance, edited like the inspector field).
#include "../../renderer/skia_scene_draw.hpp"
#include "vecto/core/spatial.hpp"

#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {
class Document;
struct EditorCameraView;
struct EvaluatedScene;
} // namespace vecto::core

namespace vecto::ui::windows {
// A camera's gizmo with what it was drawn from: the camera (lens, frame size, pose), the view the
// canvas draws through and the board's placement.
struct CameraGizmo final {
  renderer::CameraGizmoOverlay drawn;
  core::CameraView camera;
  core::CameraView view;
  core::AffineTransform board_to_world;
};

// One camera's gizmo drawing. Segments are clipped to the view's depth range; a segment the view's
// lens cannot draw is left out.
[[nodiscard]] renderer::CameraGizmoOverlay camera_gizmo(const core::CameraView& camera, const core::CameraView& view,
                                                        const core::AffineTransform& board_to_world);

// The gizmo of every camera in `document` (sampled for this frame) whose board has a 3-D view
// (`board_view`), except the camera that view looks through. `scene` supplies the output cameras as
// evaluated; `editor_camera` is the free view, if any.
[[nodiscard]] std::vector<CameraGizmo> camera_gizmos(
    const core::Document& document, const core::EvaluatedScene& scene, const core::EditorCameraView* editor_camera,
    const std::function<std::optional<core::CameraView>(const core::Uuid&)>& board_view);

// Adds `gizmos` to the overlay, marking the selected cameras (and the focus handle of `active`,
// hovered or dragged), with each focus plane's label.
void append_camera_gizmos(renderer::CanvasOverlay&, std::vector<CameraGizmo> gizmos, std::span<const core::Uuid> selected,
                          std::optional<core::Uuid> active, double device_scale);

// The camera whose gizmo lies under `view` (canvas view pixels): within a few pixels of its body, or
// closer still to one of its field-of-view, focus or crosshair lines. `body` tells which.
struct CameraGizmoHit final {
  core::Uuid camera;
  bool body{};
};
[[nodiscard]] std::optional<CameraGizmoHit> camera_gizmo_at(std::span<const CameraGizmo>, const core::CanvasProjection&,
                                                            core::Point view);

// The selected camera whose focus handle lies under `view` (canvas view pixels).
[[nodiscard]] const CameraGizmo* focus_handle_at(std::span<const CameraGizmo>, std::span<const core::Uuid> selected,
                                                 const core::CanvasProjection&, core::Point view);

// A focus handle drag: the camera, its pose and view as pressed.
struct FocusHandleDrag final {
  core::Uuid camera;
  core::CameraView pose;
  core::CameraView view;
  core::AffineTransform board_to_world;
  core::Point press_view{};
  bool changed{};
};
// The focus distance (centimetres) whose plane centre sits nearest `world` (canvas world
// coordinates) along the camera's lens axis as the view draws it; none where the axis cannot be
// followed (seen end-on, or the point lies behind the lens).
[[nodiscard]] std::optional<double> focus_distance_at(const FocusHandleDrag&, core::Point world);
} // namespace vecto::ui::windows
