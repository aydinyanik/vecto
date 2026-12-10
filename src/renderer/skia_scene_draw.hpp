#pragma once
#include "skia_canvas_overlay.hpp"
#include "vignette_overlay.hpp"
#include "skia_field_heat_map.hpp"
#include "tracking_overlay.hpp"
#include "audio_waveform_overlay.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/document_view_settings.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include "vecto/core/motion_path.hpp"
#include "vecto/core/recording_motion.hpp"
#include "vecto/core/rig_weight_overlay.hpp"
#include "vecto/core/null_display.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "parameter_handle_symbols.hpp"
#include "canvas_background_palette.hpp"
#include "vecto/core/point_cloud.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/core/snapping.hpp"

#include <array>
#include <chrono>
#include <functional>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class SkCanvas;
class SkImage;
class SkPaint;
namespace vecto::core { struct FieldHeatMap; }

namespace vecto::renderer {

struct SceneDamage;
class RetainedScopeIdentities;

inline constexpr core::Color kCanvasBackground{13, 13, 13, 255};

// Transient view decoration submitted with a scene frame. It is renderer input only and
// never becomes authoritative document or evaluated geometry.
struct PathNodeOverlay final {
  core::Point anchor{};
  std::optional<core::Point> incoming;
  std::optional<core::Point> outgoing;
  bool selected{};
  bool live_corner{};
  bool tag_member{};
  bool hovered{};
  bool incoming_hovered{};
  bool outgoing_hovered{};
  bool operator==(const PathNodeOverlay&) const = default;
};

struct PathGradientStopOverlay final {
  core::Uuid stop;
  core::Point world{};
  core::Color color{};
  bool endpoint{};
  friend bool operator==(const PathGradientStopOverlay&,
                         const PathGradientStopOverlay&) = default;
};

struct ShapeBuilderRegionOverlay final {
  std::shared_ptr<const core::CanonicalPath> geometry;
  bool active{};
  friend bool operator==(const ShapeBuilderRegionOverlay&,
                         const ShapeBuilderRegionOverlay&) = default;
};

struct PencilPreviewOverlay final {
  std::vector<core::Point> points;
  bool closed{};
  std::optional<core::Point> rope_pointer;
  std::vector<core::Point> nodes;
  std::shared_ptr<const core::DrawItem> brush;
  std::shared_ptr<const core::CanonicalPath> projected_path;
  // Blob Brush: the stroke previews at its document-unit width and color.
  double blob_width{};
  core::Color blob_color{};
  friend bool operator==(const PencilPreviewOverlay&,
                         const PencilPreviewOverlay&) = default;
};

struct PenPreviewOverlay final {
  std::array<core::Point, 4> cubic{};
  bool cubic_segment{};
  std::optional<core::Point> marker;
  std::optional<core::Point> incoming_handle;
  std::optional<core::Point> outgoing_handle;
  bool closing{};
  bool inserting{};
  bool deleting{};
  std::shared_ptr<const core::CanonicalPath> projected_path;
  bool operator==(const PenPreviewOverlay&) const = default;
};

struct PointCloudOverlayPoint final {
  core::Point world{};
  core::Point direction_world{};
  double value{1.0};
  std::optional<core::Color> color;
  double size{};
  core::Point scale{1,1};
  bool show_orientation{};
  friend bool operator==(const PointCloudOverlayPoint&,
                         const PointCloudOverlayPoint&) = default;
};

struct StrokeWidthOverlayPoint final {
  core::Point center{};
  core::Point left{};
  core::Point right{};
  bool selected{};
  friend bool operator==(const StrokeWidthOverlayPoint&,
                         const StrokeWidthOverlayPoint&) = default;
};

struct HingeOverlay final {
  core::Point a, b;
  bool selected{}, limited{};
  double lower{}, upper{}, axis{};
  core::ConstraintKind kind{core::ConstraintKind::hinge};
  core::Point rest, rail_lower, rail_upper;
  bool motor_active{},motor_saturated{};double motor_command{};
  bool broken{};
  friend bool operator==(const HingeOverlay&,const HingeOverlay&)=default;
};
using core::TransparencyBackground;

// Rig decorations (editor-only): bone glyphs, End/Bend Target markers and the
// tip-to-target link that shows an unreached chain's residual.
// The length grip at a Bone's tip end, in logical pixels back along the bone; with a
// child Bone at the tip it starts kBoneTipGripNear back, leaving the joint to the child.
inline constexpr double kBoneTipGripNear = 6, kBoneTipGripFar = 16;
struct BoneOverlay final {
  core::Point pivot, tip;
  bool selected{}, solved{};
  bool tip_active{};  // the tip end is hovered or dragged to change the length
  // ARGB of a shown weight overlay or of the Character chain the Bone belongs to; 0 when none.
  std::uint32_t tint{};
  bool emphasized{};  // in the Character section's active chain: drawn stronger
  friend bool operator==(const BoneOverlay&, const BoneOverlay&) = default;
};
// A Character chain of parts that are not Bones: a line through their pivots, in the chain's
// colour (ARGB), stronger for the active chain. Editor-only, like the bone glyphs.
struct CharacterChainOverlay final {
  std::vector<core::Point> pivots;
  std::uint32_t color{};
  bool emphasized{};
  friend bool operator==(const CharacterChainOverlay&, const CharacterChainOverlay&) = default;
};
// A plain Null's rig shape (core::null_shape_contours), in canvas world coordinates;
// drawn only while View › Helpers is on, never in rendered or exported frames.
struct NullShapeOverlay final {
  std::vector<core::NullShapeContour> contours;
  std::uint32_t color{};    // ARGB, display sRGB
  double line_width{1.5};   // logical pixels
  bool selected{};
  friend bool operator==(const NullShapeOverlay&, const NullShapeOverlay&) = default;
};
struct RigTargetOverlay final {
  core::Point at;
  bool selected{}, bend{};
  friend bool operator==(const RigTargetOverlay&, const RigTargetOverlay&) = default;
};
struct RigLinkOverlay final {
  core::Point from, to;
  bool reached{};
  friend bool operator==(const RigLinkOverlay&, const RigLinkOverlay&) = default;
};
// A rig point handle: a Setup Mode joint (rigging Stage 11d), or the posing joint or
// free base under the pointer. `active` while it is dragged; `hovered` (or active) orange.
struct RigJointOverlay final {
  core::Point at;
  bool active{}, hovered{};
  friend bool operator==(const RigJointOverlay&, const RigJointOverlay&) = default;
};
// A Mesh Rig Binding's posed mesh as edges, in canvas world coordinates.
struct RigMeshOverlay final {
  std::vector<core::Point> points;
  std::vector<std::uint32_t> edges;  // index pairs
  friend bool operator==(const RigMeshOverlay&, const RigMeshOverlay&) = default;
};
// A text label the UI rendered in the interface theme, drawn on the presented image
// beside a world anchor. The image keeps its uploaded texture across repaints.
class OverlayLabelImage final {
 public:
  // Premultiplied BGRA bytes (Qt's ARGB32_Premultiplied), `width` x `height` device pixels.
  OverlayLabelImage(std::int32_t width, std::int32_t height, std::vector<std::uint8_t> bgra);
  void draw(SkCanvas&, float x, float y) const;
  [[nodiscard]] std::int32_t width() const noexcept;
  [[nodiscard]] std::int32_t height() const noexcept;
 private:
  struct Data;
  std::shared_ptr<const Data> data_;
};
struct OverlayLabel final {
  core::Point at;      // world anchor
  core::Point offset;  // logical pixels from the anchor to the image's top-left corner
  std::shared_ptr<const OverlayLabelImage> image;
  friend bool operator==(const OverlayLabel&, const OverlayLabel&) = default;
};
struct ParentMarkerOverlay final {
  core::Point world;
  bool selected{};
  bool operator==(const ParentMarkerOverlay&) const = default;
};

inline constexpr double kOriginCircleRadius = 32.0;

// Renderer-owned, immutable frame submission for a standalone native preview.
// Reuses the application's working surface and display/presentation pipeline.
class PixelPreviewImage;
class CanvasPreview {
 public:
  virtual ~CanvasPreview() = default;
  virtual void draw(SkCanvas&, std::uint32_t, std::uint32_t, double device_scale) const = 0;
};

struct RecordingPathOverlay final {
  std::shared_ptr<const core::RecordingMotion> path;
  core::AffineTransform world;
  double width{},height{},seconds{};
  bool cleaned{};
  [[nodiscard]] core::Point position(const core::RecordingMotionPoint& p,bool clean) const {
    return core::transform_point(world,core::recording_video_point(p.input,
        clean ? p.clean : core::Point{double(p.input.x),double(p.input.y)},width,height));
  }
  friend bool operator==(const RecordingPathOverlay&,const RecordingPathOverlay&)=default;
};
// A shadow catcher's 2.5D outline (core::catcher_outlines), in canvas world coordinates.
struct CatcherOutlineOverlay final {
  std::array<core::Point, 4> corners;
  bool selected{};
  friend bool operator==(const CatcherOutlineOverlay&, const CatcherOutlineOverlay&) = default;
};
// An area light's 2.5D outline and aim segment (core::area_light_outlines), in canvas
// world coordinates.
struct LightOutlineOverlay final {
  std::array<core::Point, 4> corners;
  std::array<core::Point, 2> aim;
  bool selected{};
  friend bool operator==(const LightOutlineOverlay&, const LightOutlineOverlay&) = default;
};
// A camera's 3-D gizmo as drawn through the view, in canvas world coordinates: the body
// segments (box, lens hood, top handle), the field-of-view segments (lens to frame corners, and
// the frame) and the focus plane at the camera's focus distance with the frustum's dashed
// continuation to it, each already clipped to the view (camera_gizmo_overlay.hpp).
struct CameraGizmoOverlay final {
  core::Uuid camera;
  std::vector<std::array<core::Point, 2>> body;
  std::vector<std::array<core::Point, 2>> frustum;
  std::vector<std::array<core::Point, 2>> focus;
  // The crosshair at the focus plane's centre (solid, so the focus point can be aimed precisely),
  // and that centre: a selected camera shows a white handle there that drags the focus distance.
  std::vector<std::array<core::Point, 2>> crosshair;
  std::optional<core::Point> focus_center;
  bool focus_handle_active{};  // hovered or dragged
  // Where the focus plane's label goes (the middle of its top edge as drawn), and the distance it shows
  // (centimetres, as the camera stores it).
  std::optional<core::Point> focus_anchor;
  double focus_distance{};
  bool selected{};
  friend bool operator==(const CameraGizmoOverlay&, const CameraGizmoOverlay&) = default;
};
// Clone Stamp feedback in world space: the source marker, and (hovering) the
// rasters the next stroke would copy, shifted from `source` to the brush at `center`.
struct CloneStampOverlay final {
  core::Point source{}, center{};
  double radius{};
  double opacity{1};  // the preview's, so the artwork under the brush stays visible
  std::vector<core::RigWeightOverlayRaster> rasters;
  friend bool operator==(const CloneStampOverlay&, const CloneStampOverlay&) = default;
};

struct CanvasOverlay final {
  std::optional<VignetteOverlay> vignette;
  TrackingOverlay tracking;
  std::optional<core::ViewOrientationGizmo> view_orientation;
  std::optional<core::SpatialPoint> view_orientation_hover;
  core::SpatialViewControl spatial_view_control{};
  std::optional<core::SpatialMoveGizmo> spatial_move;
  unsigned spatial_move_handle{};
  struct PerspectiveLine {
    core::Point first, second;
    core::Color color;
    friend bool operator==(const PerspectiveLine&, const PerspectiveLine&) = default;
  };
  std::vector<PerspectiveLine> perspective_guides;
  // The open Tween bar's match lines (key cel A's points to their partners on B), world space.
  std::vector<PerspectiveLine> tween_match_lines;
  // Shadow catchers drawn with the path tracer on or off, so they can be placed.
  std::vector<CatcherOutlineOverlay> catcher_outlines;
  // Area lights drawn with the path tracer on or off, so they can be placed and aimed.
  std::vector<LightOutlineOverlay> light_outlines;
  // Cameras seen from a free view (or another camera), so their place and field of view show.
  std::vector<CameraGizmoOverlay> camera_gizmos;
  // The selected points of a Gaussian Splat (gaussian-splats.md section 12), in canvas world
  // coordinates; evenly thinned by the canvas when very many are selected.
  std::vector<core::Point> selected_splat_points;
  struct PerspectiveHandle {
    core::Point world;
    bool diamond{}, hovered{};
    friend bool operator==(const PerspectiveHandle&, const PerspectiveHandle&) = default;
  };
  std::vector<PerspectiveHandle> perspective_handles;
  std::vector<std::vector<core::Point>> text_selection_polygons;
  std::optional<std::array<core::Point, 2>> text_caret;
  std::shared_ptr<const CanvasPreview> preview;
  // View > Pixel Preview (OUTPUT-005): replaces its artboard's artwork with the
  // export pipeline's frame, drawn with hard pixels. Null when Pixel Preview is off.
  std::shared_ptr<const PixelPreviewImage> pixel_preview;
  std::shared_ptr<const FieldHeatMapOverlay> field_heat_map;
  std::uint32_t field_heat_map_color{0xFFFF2020u}; // RGB tint; overlay opacity is fixed.
  // Viewport-only optical-flow inspection of retimed video: 0 off, 1 flow colors,
  // 2 vectors, 3 occlusion. Never part of rendered, cached or exported frames.
  std::uint8_t video_flow_debug{};
  std::vector<std::shared_ptr<const core::MotionPath>> motion_paths;
  std::optional<RecordingPathOverlay> recording_path;
  double motion_path_frame{};
  std::optional<core::Uuid> active_motion_path;
  std::vector<core::Point> motion_path_pivots;
  std::vector<ParentMarkerOverlay> parent_markers;
  TransparencyBackground transparency_background{TransparencyBackground::white};
  bool show_overlays{true}; // Preview surfaces retain background settings without editing decorations.
  bool light_workspace_background{};
  CanvasBackgroundPalette background_palette;
  bool hide_artboard_bounds{true};
  // View > Show Tile Repeats: ghosted copies around each seamless artboard. A view
  // preference, never part of rendered, cached or exported frames.
  bool show_tile_repeats{};
  std::vector<HingeOverlay> hinges;
  std::vector<BoneOverlay> bones;
  std::vector<CharacterChainOverlay> character_chains;
  std::vector<NullShapeOverlay> null_shapes;
  std::vector<AudioWaveformOverlay> audio_waveforms;
  std::vector<core::RigWeightOverlayMesh> rig_weights;
  std::vector<RigTargetOverlay> rig_targets;
  std::vector<RigLinkOverlay> rig_links;
  // Mirror Bones' mirror line (two far points on it, canvas world), dashed.
  std::optional<std::array<core::Point, 2>> rig_mirror_line;
  // Weight painting with Mirror: the second brush ring, world space.
  std::vector<core::Point> rig_mirror_brush;
  std::vector<RigJointOverlay> rig_joints;
  std::vector<std::shared_ptr<const RigMeshOverlay>> rig_meshes;
  std::vector<OverlayLabel> labels;
  std::vector<std::vector<core::Point>> collision_shapes;
  std::vector<std::array<core::Point,4>> artboard_bleed_guides, artboard_margin_guides;
  // Open force arrows: tail, tip, and the two arrowhead ends.
  std::vector<std::array<core::Point, 4>> force_arrows;
  // Workspace-only grid/snap decoration. The background grid is painted below
  // artboards; the pointer grid and feedback are painted above artwork.
  core::SnapPreferences snap_preferences{};
  bool snapping_interaction_active{};
  std::optional<core::Point> pointer_world;
  std::optional<core::Point> snapping_label_world;
  std::vector<core::SnapOverlayPrimitive> snapping_feedback;
  // Authored geometry is changing under a pointer. Transient renderer state only;
  // retained-buffer damage does not depend on it.
  bool interaction_active{};
  bool show_point_cloud{};
  core::Color point_cloud_color{103, 181, 166, 255};
  double point_cloud_size{3.0};
  bool point_cloud_show_orientation{};
  std::shared_ptr<const std::vector<PointCloudOverlayPoint>> point_cloud_points;
  bool show_point_cloud_brush{};
  core::Point point_cloud_brush_center{};
  std::vector<core::Point> point_cloud_brush_outline;
  // Paint tool, Shift held: outline of the straight line a click would draw, world units.
  std::vector<core::Point> paint_line_preview;
  std::optional<core::Color> point_cloud_brush_fill;  // hover preview: tip filled with the paint color
  std::optional<CloneStampOverlay> clone_stamp;
  core::PointCloudBrushMode point_cloud_brush_mode{
      core::PointCloudBrushMode::place};
  std::array<core::Point, 4> world_quad{};
  // The selection shown as marching ants (drawn from its coverage on the GPU).
  core::PixelMask pixel_selection_outline;
  core::AffineTransform pixel_selection_to_world;
  float pixel_selection_dash_phase{};
  // Displays other than marching ants draw coverage instead of contours: the
  // mask, or a Quick Mask stroke's tiles (coverage = luminance x alpha) while
  // it is painted. Both are in pixel_selection_to_world's layer pixels.
  core::PixelSelectionDisplay pixel_selection_display{};
  core::PixelMask pixel_selection_mask;
  std::shared_ptr<const core::PaintTileMap> pixel_selection_tiles;
  std::vector<core::Point> pixel_selection_gesture;
  // Smart Pixel Select prompts in world space: Magnetic Lasso anchors and Object
  // points that include (squares), and Object points that exclude (circles).
  std::vector<core::Point> pixel_selection_anchors, pixel_selection_exclusions;
  std::optional<std::array<core::Point, 9>> pixel_transform_handles;
  // Fill tool hover preview (docs/features/fill.md): the region tinted with the
  // fill color and its virtual gap closures as ants, in layer pixels.
  std::shared_ptr<const core::PixelSelectionContours> fill_preview_contours;
  std::shared_ptr<const core::PixelSelectionContours> fill_closure_contours;
  core::AffineTransform fill_preview_to_world;
  core::Color fill_preview_color{};  // sRGB
  core::Point world_pivot{};
  // Transient command-search locator. It never enters authoritative document
  // state and animates by changing only dash_phase in retained overlay damage.
  bool show_command_search_preview{};
  bool command_search_preview_has_bounds{};
  std::array<core::Point, 4> command_search_preview_quad{};
  core::Point command_search_preview_pivot{};
  float command_search_preview_dash_phase{};
  // Matches the transient UI handle ordinal: resize 0-7, rotate 8, pivot 9,
  // primary deformer 10, primitive parameters 11-17, secondary deformers 18-20,
  // effects 21-22, Field widgets 23-27, and Extrude vector 28. -1 means none.
  std::int16_t hovered_handle{-1};
  bool show_handles{};
  // Circle mode reuses ordinals 9 for move, 8 for rotation, and 3 for uniform scale.
  bool origin_circle{};
  bool origin_circle_scale{};
  bool resize_handles_disabled{};
  // Artistic Text range widget: a curve interval plus two right-isosceles
  // triangular bookends. All points are disposable document-space overlay data.
  bool show_artistic_text_handles{};
  core::CanonicalPath artistic_text_guide;
  std::shared_ptr<const core::CanonicalPath> sampler_probe;
  std::shared_ptr<const core::CanonicalPath> graph_preview;
  core::Point artistic_text_start{};
  core::Point artistic_text_end{};
  core::Point artistic_text_start_curve{};
  core::Point artistic_text_end_curve{};
  core::Point artistic_text_start_tangent{1.0, 0.0};
  core::Point artistic_text_end_tangent{1.0, 0.0};
  bool artistic_text_start_hovered{};
  bool artistic_text_end_hovered{};
  bool show_marquee{};
  bool marquee_dashed{};
  bool show_bend_handle{};
  bool show_deformer_handles{};
  std::vector<std::vector<core::Point>> deformer_guides;
  bool show_deformer_radius{};
  // World-space center and the two transformed local radius axes.
  std::array<core::Point, 3> deformer_radius_frame{};
  std::array<core::Point, 260> deformer_handles{};
  std::array<ParameterHandleSymbol,260> deformer_symbols{};
  std::uint16_t deformer_handle_count{};
  bool deformer_handles_read_only{};  // graph-driven Envelope corners: hollow handles
  std::uint16_t deformer_grid_selected_knot{};
  std::uint8_t deformer_grid_columns{};
  std::uint8_t deformer_grid_rows{};
  bool show_primitive_handles{};
  core::Point primitive_handle_center{};
  std::array<core::Point, 7> primitive_handles{};
  std::array<ParameterHandleSymbol,7> primitive_symbols{};
  std::uint8_t primitive_handle_count{};
  bool show_cloner_handles{};
  bool cloner_radial{};
  core::Point cloner_center{};
  // Linear: start, end, one-step extent. Radial: radius, start, end.
  std::array<core::Point, 5> cloner_handles{};
  std::array<ParameterHandleSymbol,5> cloner_symbols{};
  std::uint8_t cloner_handle_count{};
  std::vector<core::Point> cloner_reference_points;
  bool show_extrude_handles{};
  bool extrude_hovered{};
  core::Point extrude_center{};
  core::Point extrude_handle{};
  bool show_maze_handles{};
  std::array<core::Point,2> maze_handles{}, maze_openings{};
  std::uint8_t maze_hovered_handle{};
  // A selected graph node's handles (procedural-materials.md 6.3), canvas world space: the
  // guides from each handle to what it relates to, and the handles with their symbols.
  std::vector<std::vector<core::Point>> graph_node_guides;
  std::vector<core::Point> graph_node_handles;
  std::vector<ParameterHandleSymbol> graph_node_symbols;
  std::uint8_t graph_node_hovered_handle{};  // one-based; zero: none
  bool show_field_handles{};
  std::vector<std::vector<core::Point>> layout_guides;
  // Selected Pattern cell (solid) and its lattice neighbours (dashed), world space.
  std::vector<std::vector<core::Point>> pattern_cells;
  std::array<core::Point, 8> layout_handles{};
  std::array<ParameterHandleSymbol, 8> layout_symbols{};
  std::array<bool, 8> layout_handle_visible{};
  std::uint8_t layout_hovered_handle{};
  bool field_locked{};
  core::Point field_origin{};
  core::Point field_rotation_anchor{};
  std::vector<std::vector<core::Point>> field_guides;
  std::array<core::Point, 6> field_handles{};
  std::array<ParameterHandleSymbol,6> field_symbols{};
  std::array<bool, 6> field_handle_square{};
  std::uint8_t field_handle_count{};
  std::uint8_t field_hovered_handle{};
  bool show_effect_handles{};
  bool effect_is_shadow{};
  bool effect_is_center{};
  bool effect_has_radius{};
  core::Point effect_radius_y{};
  bool effect_is_projected{};
  bool effect_projected_silhouette{};
  bool effect_is_transition{};
  bool effect_is_corner_pin{};
  bool effect_handles_read_only{};  // graph-driven parameters: hollow handles
  // Lens Flare guide (canvas world): handles are Light, outer ring and Lens Center;
  // the dashed light-centre axis and one marker per ghost.
  bool effect_is_lens_flare{};
  std::array<core::Point, 2> effect_axis{};
  std::vector<core::Point> effect_markers;
  // Bright Spots (LF-4b): one marker per detected spot; dimmed ones are suppressed by
  // Min Spacing or past Max Lights.
  struct SpotMarker final {
    core::Point position{};
    bool dimmed{};
    friend bool operator==(const SpotMarker&, const SpotMarker&) = default;
  };
  std::vector<SpotMarker> effect_spot_markers;
  std::array<ParameterHandleSymbol,8> effect_symbols{};
  std::array<core::Point, 4> effect_quad{};
  std::uint8_t effect_hovered_handle{};
  core::Point effect_anchor{};
  std::array<core::Point, 8> effect_handles{};
  std::uint8_t effect_handle_count{};
  bool show_path_nodes{};
  bool show_point_selection_tag{};
  std::vector<PathNodeOverlay> path_nodes;
  std::optional<PenPreviewOverlay> pen_preview;
  std::optional<PencilPreviewOverlay> pencil_preview;
  std::vector<PencilPreviewOverlay> pencil_cleanup_preview;
  std::vector<core::Uuid> pencil_cleanup_originals;
  bool show_stroke_width{};
  std::vector<StrokeWidthOverlayPoint> stroke_width_points;
  bool show_material_gradient{};
  // Linear mappings move from their midpoint. Radial/conic/diamond/noise
  // mappings use their canonical origin as the move handle.
  bool material_gradient_move_origin{};
  core::Point material_gradient_origin{};
  core::Point material_gradient_axis{};
  std::uint8_t material_gradient_hovered_handle{};
  std::vector<PathGradientStopOverlay> material_gradient_stops;
  // endpoint denotes selection for these independent color-point handles.
  std::vector<PathGradientStopOverlay> freeform_gradient_points;
  bool show_path_gradient{};
  bool path_gradient_closed{};
  core::Point path_gradient_seam{};
  std::vector<PathGradientStopOverlay> path_gradient_stops;
  bool show_gradient_sample_stroke{};
  std::vector<core::Point> gradient_sample_stroke;
  bool show_shape_builder{};
  core::ShapeBuilderMode shape_builder_mode{core::ShapeBuilderMode::intersect};
  bool shape_builder_subtracting{};
  std::vector<ShapeBuilderRegionOverlay> shape_builder_regions;
  bool bend_limited{true};
  bool bend_vertical{};
  double bend_start{};
  double bend_end{1.0};
  bool operator==(const CanvasOverlay&) const = default;
};

struct SceneDrawMetrics final {
  std::uint64_t stroke_outline_cache_hits{}, stroke_outline_builds{};
  std::size_t stroke_outline_cache_bytes{};
  std::uint64_t mesh_stroke_cache_hits{}, mesh_stroke_builds{};
  std::uint64_t mesh_stroke_pathops_builds{};
  std::size_t mesh_stroke_cache_bytes{};
  std::uint64_t brush_cache_hits{}, brush_cache_misses{}, brush_path_builds{};
  std::uint64_t brush_mesh_batches{}, brush_mesh_uploads{};
  std::size_t brush_cache_bytes{};
  std::uint64_t image_uploads{}, image_upload_bytes{}, image_cache_hits{};
  std::uint64_t retime_flow_estimates{}, retime_flow_cache_hits{}, retime_syntheses{};
  std::uint64_t artboards_visited{};
  std::uint64_t clip_groups{};
  std::uint64_t active_markers{};
  std::uint64_t items_visited{};
  std::uint64_t instance_records{};
  std::uint64_t instance_batches{};
  std::uint64_t path_resources_created{};
  std::uint64_t path_resources_updated{};
  std::uint64_t path_cache_entries{};
  std::uint64_t path_cache_pruned{};
  std::uint64_t path_cache_reuse_probes{};
  std::uint64_t text_raster_cache_hits{};
  std::uint64_t text_raster_cache_misses{};
  std::uint64_t text_raster_cache_evictions{};
  std::size_t text_raster_cache_bytes{};
  std::uint64_t stroke_raster_cache_hits{};
  std::uint64_t stroke_raster_cache_misses{};
  std::uint64_t retained_appearance_cache_hits{};
  std::uint64_t retained_appearance_cache_misses{};
  std::uint64_t retained_appearance_cache_evictions{};
  std::uint64_t retained_appearance_cache_bypasses{};
  std::uint64_t retained_appearance_surface_allocations{};
  std::uint64_t retained_appearance_cache_entries{};
  std::size_t retained_appearance_cache_bytes{};
  std::size_t retained_appearance_largest_entry_bytes{};
  std::uint64_t retained_clip_cache_hits{};
  std::uint64_t retained_clip_cache_misses{};
  std::uint64_t retained_clip_cache_bypasses{};
  std::uint64_t retained_clip_surface_allocations{};
  std::uint64_t retained_clip_transient_paths{};
  std::uint64_t retained_clip_transient_releases{};
  std::size_t retained_clip_transient_borrowed_elements{};
  std::size_t retained_clip_transient_required_elements{};
  std::uint64_t retained_clip_animation_evictions{};
  std::uint64_t retained_clip_cache_entries{};
  std::size_t retained_clip_largest_entry_bytes{};
  std::uint64_t retained_surface_pool_reuses{};
  std::uint64_t retained_surface_pool_evictions{};
  std::uint64_t retained_surface_pool_entries{};
  std::size_t retained_surface_pool_bytes{};
  std::uint64_t effect_stages{};
  std::uint64_t effect_cache_hits{};
  std::uint64_t effect_cache_misses{};
  std::uint64_t effect_cache_evictions{};
  std::uint64_t effect_cache_entries{};
  std::size_t effect_cache_bytes{};
  std::uint64_t effect_surface_allocations{};
  // FX Graph scheduler (docs/features/fx-graph.md, section 6): copies made for an image
  // with more than one reader, and the most step results held at once in one graph.
  std::uint64_t fx_graph_explicit_copies{};
  std::uint64_t fx_graph_retained_peak{};
  // Graph steps whose kept result stood in for them (skia_fx_branch_cache.hpp).
  std::uint64_t fx_graph_reused_steps{};
  // Data images (docs/features/procedural-materials.md, section 14.3): kept results stored as
  // one channel, and those kept at four channels because the backend has no one-channel format.
  std::uint64_t fx_graph_single_channel_kept{};
  std::uint64_t fx_graph_data_format_fallbacks{};
  // The last effect item's raster density and whether its raster is filtered when drawn.
  double effect_raster_scale{};
  bool effect_filtered_sampling{};
  std::uint64_t effect_surface_failures{};
  std::uint64_t image_surface_failures{};
  // Camera lens redistortion (TRACK-004; skia_camera_lens.hpp): level layers allocated, the largest
  // layer memory of one draw, draws whose outer level held less resolution than the lens needs, and
  // pieces drawn without their camera's lens (a perspective/anisotropic canvas or a failed layer).
  std::uint64_t camera_lens_layers{};
  std::size_t camera_lens_largest_bytes{};
  std::uint64_t camera_lens_reduced{};
  std::uint64_t camera_lens_fallbacks{};
  // Paint Layer tiles are still converting to the zoom's level of detail, or a
  // live Datamosh replay is still catching up, within a per-frame budget: draw
  // another frame to finish them.
  bool paint_refine_pending{};
  double particle_replay_gpu_ms{}; // Largest completed simulation chunk observed this draw.
  // Effect stages drawn from incomplete state; their results are never cached.
  std::uint64_t provisional_effect_stages{};
  std::uint64_t effect_oversized_clamps{};
  std::uint64_t material_tile_cache_hits{};
  std::uint64_t material_tile_cache_misses{};
  std::uint64_t material_tile_cache_evictions{};
  std::uint64_t material_tile_cache_entries{};
  std::size_t material_tile_cache_bytes{};
  std::uint64_t material_tile_allocations{};
  std::uint64_t material_sampled_pixels{};
  std::uint64_t material_shader_updates{};
  std::uint64_t material_mapping_meshes{};
  std::uint64_t material_mapping_triangles{};
  std::uint64_t material_mapping_folds{};
  std::uint64_t material_mapping_fallbacks{};
  std::uint64_t smooth_blend_mesh_plans{};
  std::uint64_t smooth_blend_mesh_draws{};
  std::uint64_t smooth_blend_mesh_cache_hits{};
  std::uint64_t smooth_blend_mesh_vertices{};
  std::uint64_t gpu_readbacks{};
  std::uint64_t path_gradient_intervals{};
  std::size_t largest_effect_surface_bytes{};
  std::uint64_t draw_calls{};
  double duration_ms{};
};

// Propagates nested quality failures and completion state to output and caches.
inline void accumulate_quality_failures(SceneDrawMetrics& destination, const SceneDrawMetrics& source) noexcept {
  destination.effect_surface_failures += source.effect_surface_failures;
  destination.image_surface_failures += source.image_surface_failures;
  destination.effect_oversized_clamps += source.effect_oversized_clamps;
  destination.material_mapping_fallbacks += source.material_mapping_fallbacks;
  destination.provisional_effect_stages += source.provisional_effect_stages;
  destination.paint_refine_pending = destination.paint_refine_pending || source.paint_refine_pending;
}
[[nodiscard]] inline bool has_quality_failures(const SceneDrawMetrics& metrics) noexcept {
  return metrics.effect_surface_failures || metrics.image_surface_failures ||
      metrics.effect_oversized_clamps || metrics.material_mapping_fallbacks;
}
// Incomplete results that a later draw can improve: never retain them in a cache.
// Oversized clamps and mapping fallbacks repeat identically, so they stay cacheable.
[[nodiscard]] inline bool has_transient_failures(const SceneDrawMetrics& metrics) noexcept {
  return metrics.effect_surface_failures || metrics.image_surface_failures ||
      metrics.provisional_effect_stages || metrics.paint_refine_pending;
}

// Repeated solid paths (including text), common-frame solid runs, and dense
// plain strokes share this bounded cache.
class TextRasterCache final {
 public:
  explicit TextRasterCache(std::size_t byte_budget = 32U * 1024U * 1024U);
  ~TextRasterCache();
  TextRasterCache(const TextRasterCache&) = delete;
  TextRasterCache& operator=(const TextRasterCache&) = delete;
  void clear() noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
  [[nodiscard]] std::size_t entries() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  [[nodiscard]] bool draw_solid_fill(SkCanvas&,
                                 const std::shared_ptr<const core::CanonicalPath>&,
                                 core::Color, float, double, SceneDrawMetrics&);
  [[nodiscard]] std::size_t draw_solid_batch(SkCanvas&, std::span<const core::DrawItem>,
                                 core::AffineTransform, double, SceneDrawMetrics&, bool);
  // Interactive particle batch as one instanced mesh of cached template stamps.
  [[nodiscard]] bool draw_particle_batch(SkCanvas&, const core::DrawItem&, core::AffineTransform,
      const std::function<void(SkCanvas&, const core::DrawItem&)>&, SceneDrawMetrics&);
  [[nodiscard]] bool draw_stroke(SkCanvas&,
                                 const std::shared_ptr<const core::CanonicalPath>&,
                                 const SkPaint&, core::Color, core::StrokeAlignment,
                                 double, SceneDrawMetrics&);
  friend SceneDrawMetrics draw_evaluated_scene(
      SkCanvas&, const core::EvaluatedScene&, std::uint32_t, std::uint32_t,
      core::CanvasCamera, double, double, double, TextRasterCache*,
      class RetainedAppearanceCache*, const CanvasOverlay*, bool, const core::CanvasProjection*,
      const struct SceneDrawOverrides*);
};

// Bounded renderer-owned cache for generated ordered appearance composites.
// Entries are disposable Skia resources and never document or serialized state.
class RetainedAppearanceCache final {
 public:
  explicit RetainedAppearanceCache(std::size_t byte_budget = 16U * 1024U * 1024U);
  ~RetainedAppearanceCache();
  RetainedAppearanceCache(const RetainedAppearanceCache&) = delete;
  RetainedAppearanceCache& operator=(const RetainedAppearanceCache&) = delete;
  void clear() noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
  [[nodiscard]] std::size_t entries() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  [[nodiscard]] bool draw_appearance(SkCanvas&, const core::DrawItem&,
                                     core::EvaluationQuality, double,
                                     SceneDrawMetrics&);
  friend SceneDrawMetrics draw_evaluated_scene(
      SkCanvas&, const core::EvaluatedScene&, std::uint32_t, std::uint32_t,
      core::CanvasCamera, double, double, double, TextRasterCache*,
      RetainedAppearanceCache*, const CanvasOverlay*, bool, const core::CanvasProjection*,
      const SceneDrawOverrides*);
};

// Draw-time variations of a top-level scene, so callers such as the appearance
// probe draw the evaluator's scene by reference instead of copying it. They do
// not propagate into nested filter-input or mask scenes.
struct Layer3DDrawProvider;
// One board drawn from a cached raster instead of its artwork (output-resolution
// playback cache); `rect` is the board-space area the image covers. With a backdrop
// (the last live viewport frame) other boards are not drawn: they keep the paused
// frame while only this board plays. Non-owning; the caller keeps both images alive.
struct PlaybackBoardImage final {
  core::Uuid artboard;
  const SkImage* image{};
  core::Rect rect{};
  const SkImage* backdrop{};
};
// The active artboard's output-resolution cache frames (Full Frames, Output
// resolution), published by the canvas: frames are application::playback_output_view
// images covering `board_rect` (board space, bleed included). Display-only targets
// (documents Output cannot capture, such as live physics) render the cache range's
// own scenes, evaluated at `scale`, onto the width x height output grid instead.
struct PlaybackOutputTarget final {
  core::Uuid artboard;
  std::string view;
  core::Rect board_rect;
  std::uint32_t width{}, height{};
  double scale{1.0};
  bool display_only{};
  friend bool operator==(const PlaybackOutputTarget&, const PlaybackOutputTarget&) = default;
};
struct SceneDrawOverrides final {
  bool full_redraw{};                        // also ignores dirty region/items
  std::optional<core::Color> artboard_color{}; // replaces every board background
  const SceneDamage* damage{};               // presenter plan; replaces dirty region/items
  // Another draw of this frame already ran (tiles): skip per-frame bookkeeping
  // such as path-cache aging and cache pruning.
  bool same_frame{};
  const RetainedScopeIdentities* scopes{};   // FX layer identities across scenes
  const Layer3DDrawProvider* layers_3d{};
  std::optional<core::Layer3DKey> source_raster_layer{};
  const PlaybackBoardImage* board_image{};
  core::AffineTransform artwork_from_world{}; // Output-only local capture frame.
};

[[nodiscard]] std::vector<std::size_t> items_intersecting_damage(
    const core::EvaluatedScene& scene, core::Rect damage);
// Evaluator bounds are expressed in document units. Expand and round damage
// outward to whole physical pixels, then return world bounds for item selection.
// Retained clearing and painting must share this hard device-pixel boundary.
[[nodiscard]] core::Rect antialias_safe_damage(
    const core::EvaluatedScene& scene, core::Rect damage,
    core::CanvasCamera camera, double logical_width, double logical_height,
    double device_scale, double device_padding = 2.0) noexcept;
[[nodiscard]] double text_linear_quantization_steps(core::Rect local_bounds) noexcept;
[[nodiscard]] double text_quantization_error_bound_device_px(core::Rect local_bounds) noexcept;

[[nodiscard]] SceneDrawMetrics draw_evaluated_scene(
    SkCanvas& canvas, const core::EvaluatedScene& scene,
    std::uint32_t pixel_width, std::uint32_t pixel_height,
    core::CanvasCamera camera = {}, double logical_width = 0.0,
    double logical_height = 0.0, double device_scale = 1.0,
    TextRasterCache* text_raster_cache = nullptr,
    RetainedAppearanceCache* retained_appearance_cache = nullptr,
    const CanvasOverlay* canvas_overlay = nullptr, bool include_chrome = true,
    // Output-only explicit pixel grid; no fitted camera or opaque canvas gutter.
    const core::CanvasProjection* output_projection = nullptr,
    const SceneDrawOverrides* overrides = nullptr);

// Live presentation only: while alive on this thread, expensive temporal replay
// (Datamosh cold seeks/edits) may stop at a shared budget, draw provisional state
// and request another frame through paint_refine_pending. Exports, playback
// warming and probes never open this scope and always render complete results.
// True when drawing `scene` on `target`'s backend would start a multi-step
// Datamosh catch-up (whose first presentations are provisional). Presenters keep
// the image on screen for an unchanged document/view instead of showing it.
[[nodiscard]] bool datamosh_catch_up_pending(const core::EvaluatedScene& scene, SkCanvas& target);
// Datamosh/Organic Flow replays drawn by a scene. A presented image shows the
// same simulated content as `scene` when its replays include all of the scene's;
// unlike document revisions, this holds across playback-cache lane documents.
using DatamoshReplays = std::vector<std::weak_ptr<const core::EvaluatedDatamoshSource>>;
[[nodiscard]] DatamoshReplays datamosh_replays(const core::EvaluatedScene& scene);
[[nodiscard]] bool same_datamosh_replays(const DatamoshReplays& presented, const core::EvaluatedScene& scene);
// `gpu_wait`: draws may wait for their own GPU work until the deadline instead of
// returning a provisional stage at once. Only for background cache warming; a live
// presentation never blocks on the GPU.
class ProgressiveDrawScope final {
 public:
  explicit ProgressiveDrawScope(std::chrono::milliseconds budget = std::chrono::milliseconds(8), bool gpu_wait = false);
  ~ProgressiveDrawScope();
  ProgressiveDrawScope(const ProgressiveDrawScope&) = delete;
  ProgressiveDrawScope& operator=(const ProgressiveDrawScope&) = delete;
 private:
  std::optional<std::chrono::steady_clock::time_point> previous_;
  bool previous_gpu_wait_{};
};

void draw_shape_builder_overlay(SkCanvas& canvas,
                                const core::CanvasProjection& projection,
                                const CanvasOverlay& overlay);



}  // namespace vecto::renderer
