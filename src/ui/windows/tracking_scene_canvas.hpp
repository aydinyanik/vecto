#pragma once
// Scene picks on the canvas (TRACK-003 T3b; spec 4.9 steps 5-11): while an alignment or placement
// pick runs (TrackingCommands::scene_pick), the point cloud of its tracker is shown whatever is
// selected, a banner at the top of the canvas says which pick comes next, a left click on the plate
// picks the nearest landmark (Place on Ground: the clicked plate point), and a click beside the plate
// cancels the pick and keeps its ordinary meaning (outside a pick nothing here takes a gesture). Esc
// cancels. A right-click on a landmark of the selected tracker's shown cloud adds a Landmark submenu
// to the ordinary canvas menu (never replaces it; review M4); on its track's marker the marker's menu
// (tracking_marker_menu.hpp) carries the same submenu.
#include "vecto/core/document_value_types.hpp"
#include <QtCore/QPoint>
#include <QtCore/QPointF>
#include <QtCore/QSize>
#include <QtCore/QString>
#include <functional>
#include <optional>

class QMenu;
class QWidget;
namespace vecto::core { struct EditorServices; struct CanvasProjection; }
namespace vecto::renderer { struct CanvasOverlay; }
namespace vecto::ui::windows {
// A left press while a scene pick runs: true when it was taken (a pick, or a refused click on the plate).
[[nodiscard]] bool scene_pick_press(core::EditorServices&, const core::CanvasProjection&, core::Point view);
// The pick banner (the shared overlay label, themed) at the top of the visible canvas.
void append_scene_pick_label(core::EditorServices&, const core::CanvasProjection&, double device_scale, QSize view_size,
                             renderer::CanvasOverlay&);
// A right-click on a landmark ring (within its drawn radius) of the selected tracker's (or its
// footage's) shown cloud, outside a pick; the canvas offers it only when no artwork or handle
// claims the click (the top pick is that footage or tracker).
struct SceneLandmarkHit final { core::Uuid tracker, track, footage; };
[[nodiscard]] std::optional<SceneLandmarkHit> scene_landmark_at(core::EditorServices&, const core::CanvasProjection&, QPointF view);
// Appends the "Landmark · <name>" submenu to the ordinary canvas context menu: Set Origin Here, Set
// Ground from Here, Known Distance from Here, Add Card Here, Place Selected Artwork Here.
void add_scene_landmark_menu(QMenu&, core::EditorServices&, const SceneLandmarkHit&, std::function<void()> changed,
                             std::function<void(QString)> failed);
} // namespace vecto::ui::windows
