#pragma once
// Per-tool session state owned by the Editor: Pen, Pencil and drawing gestures,
// perspective guides, text creation font and font browser, canvas widget modes and
// the effect compare preview. Session state, never serialized as document intent.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/projective_transform.hpp"
#include "vecto/geometry/pencil_fit.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

struct DrawItem;

// Blob Brush gesture settings. Tool state, never document intent; strokes weld
// into or cut ordinary filled paths.
struct BlobBrushSettings final {
  double size{20.0};  // document units
  Color color{76, 141, 255, 255};
  bool lock_to_selection{};  // edit only selected shapes, whatever their color
  bool pressure{true};  // pen pressure scales the diameter
  bool erase{};  // per gesture: the stroke cuts touched filled paths
  friend bool operator==(const BlobBrushSettings&, const BlobBrushSettings&) = default;
};

// Twirl brush settings are tool state, never document intent.
struct TwirlSettings final {
  double size{100.0};     // brush diameter, document units
  double rate{360.0};     // degrees per second at the brush center; positive turns counterclockwise
  double detail{3.0};     // 1-10: point density added where the brush reaches
  double simplify{50.0};  // 0-100: curve-fit tolerance on release
  friend bool operator==(const TwirlSettings&, const TwirlSettings&) = default;
};

struct BlobSweepState;

// Shared transient freehand gesture state.
struct PencilStrokeState final {
  std::vector<geometry::PencilSample> samples;
  AffineTransform screen_to_local;
  double smoothing{50.0};
  bool close_path{};
  bool pressure_available{};
  std::optional<PencilSculptTarget> sculpt_target;
  std::optional<double> knife_width;
  std::vector<Uuid> knife_targets;
  std::optional<BlobBrushSettings> blob;
  std::shared_ptr<BlobSweepState> blob_sweep;  // the Blob Brush area so far
  mutable std::shared_ptr<const DrawItem> brush_preview;
  std::optional<ProjectiveTransform> projective_screen_to_local;
  ProjectiveTransform local_to_world;
  HierarchyTarget target;
  mutable std::optional<geometry::PencilFitResult> fitted;
};

struct ToolSession final {
  std::optional<PenSession> pen_session;
  bool pen_active{};
  std::optional<PencilStrokeState> pencil_stroke;
  bool pencil_active{};
  std::optional<AppearanceEntry> drawing_brush;
  std::vector<AppearanceEntry> temporary_brushes;
  std::optional<Uuid> drawing_plane;
  DrawingSessionSettings drawing_session;
  bool perspective_guides_visible{true};
  double perspective_guide_extent{480.0};
  double perspective_guide_height{480.0};
  double perspective_grid_size{24.0};
  FontRequest text_creation_font{};
  std::vector<FontFaceInfo> fonts{{"Noto Sans", "Regular", 400, 100, 1},
                                  {"Noto Sans Arabic", "Regular", 400, 100, 2}};
  FontBrowserStatus font_status{FontBrowserStatus::ready};
  std::string font_error;
  std::uint64_t font_generation{1};
  CanvasWidgetMode widget_mode{CanvasWidgetMode::transform_box};
  CanvasResizeMode canvas_resize_mode{CanvasResizeMode::shape};
  bool move_select_active{true};
  // Move/Rotate/Scale tool option: transforming an object leaves its children where they are.
  bool keep_children_in_place{};
  bool physics_mesh_visible{};
  // Rig Setup Mode (DrawingLayerCommands::set_rig_setup_mode): Bone edits change the
  // rig setup, never key, and show without animation, constraints or bindings.
  bool rig_setup_mode{};
  std::shared_ptr<EffectCompareState> effect_compare;
  std::uint64_t effect_compare_sequence{};
};

}  // namespace vecto::core
