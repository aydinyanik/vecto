#pragma once
// Value types shared by the Editor API and its callers. Include this header, not
// editor.hpp, when a file only names these types or holds an Editor by reference.
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_value.hpp"
#include "vecto/core/text_typography_intent.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/spatial.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace vecto::application { struct SvgArtwork; struct NativeAsset; struct SetupInputAssignment; }
namespace vecto::core {
class Editor;
class EditorCore;
struct EditorServices;
struct RenderPassPlacement;
class AssetLibraryEdit;
struct CameraView;
struct SpatialPoint;
struct EffectCompareState;
struct MotionBakeRequest;
struct MotionBakeResult;
enum class HierarchyStateControl { enabled, visibility, locks };

enum class CommandId : std::uint8_t {
  new_document, create_rectangle, create_point_cloud, create_group, create_child, create_parent,
  create_sibling, set_properties, move_selection, move_hierarchy,
  duplicate_hierarchy, create_linked_instances, create_instance,
  set_instance_reference, make_instance_master,
  activate_move_select,
  toggle_canvas_widget_mode, undo, redo, delete_selection, save, save_as, open, close_document,
  create_artboard, activate_artboard, apply_artboard_name, reorder_artboard,
  apply_artboard_size, delete_artboard, reset_workspace,
  create_text, create_artistic_text, replace_text_range, set_text_properties, create_bend,
  create_wave, create_twist, create_taper, create_envelope, create_perspective,
  create_grid_warp, create_noise, create_spline, create_curl, create_bulge_pinch,
  create_boolean, create_blend, create_cloner, create_effector, create_field, set_node_enabled,
  create_circle, create_arc, create_pie, create_star, create_polygon, create_donut,
  create_line, create_arrow, create_capsule, create_cross,
  create_spiral, create_gear, create_trapezoid, create_parallelogram,
  create_speech_bubble, create_heart, create_cloud, create_crescent,
  create_teardrop, create_tetromino, create_rose, create_maurer_rose, create_lissajous, create_hypocycloid, create_fractal_curve, create_pattern_grid, create_qr_code, create_barcode, create_grid, convert_to_curves, edit_path_node, activate_pen, create_path,
  append_path_anchor, insert_path_anchor, remove_path_anchor,
  close_path_contour, open_path_contour, activate_pencil, begin_pencil_stroke,
  append_pencil_samples, commit_pencil_stroke, cancel_pencil_stroke,
  cleanup_pencil_path, add_appearance_entry,
  duplicate_appearance_entry, delete_appearance_entry, move_appearance_entry,
  set_appearance_properties, add_style_tag, move_style_tag, copy_style_tag,
  link_style_tag, make_style_unique, delete_style_tag, set_style_tag_enabled,
  add_effect, duplicate_effect, delete_effect, reorder_effect,
  set_effect_enabled, set_effect_properties, set_object_compositing,
};

enum class CanvasWidgetMode : std::uint8_t { transform_box, parameter_widgets };
enum class CanvasResizeMode : std::uint8_t { shape, transform };
enum class CloseChoice : std::uint8_t { save, discard, cancel };
enum class CreationMode : std::uint8_t {
  normal,
  child,
  parent,
  sibling,
  selection_aware,
};
enum class PropertyEditMode : std::uint8_t { absolute, add, multiply };
enum class SelectionGesture : std::uint8_t { replace, add, toggle, range, branch };
enum class AlignmentEdge : std::uint8_t {
  left, horizontal_center, right, top, vertical_center, bottom
};
enum class AlignmentReference : std::uint8_t { selection, active_artboard };
enum class DistributionKind : std::uint8_t {
  horizontal_centers, vertical_centers, horizontal_gaps, vertical_gaps
};
enum class SelectionTransformOperation : std::uint8_t {
  mirror_horizontal, mirror_vertical, rotate_clockwise_90, rotate_counterclockwise_90
};
enum class TimelineFilter : std::uint8_t { selection, document };

struct TimelineSelection final {
  std::vector<Uuid> tracks;
  std::vector<TrackKeyRef> keys;
  std::optional<TrackKeyRef> primary_key;
  bool inspect_tracks{};
  std::optional<double> visibility_frame{};
  std::vector<DrawingExposureRef> exposures{};  // Dope Sheet exposure bars, timed with keys
  std::optional<Uuid> layer{};  // The animation layer row shown in Attributes: the primary.
  std::vector<Uuid> layers{};   // Every selected layer row, the primary last, for multi-editing.
  std::vector<Uuid> clips{};    // Selected animation clip bars in Clips mode, the primary last.
  friend bool operator==(const TimelineSelection&, const TimelineSelection&) = default;
};
enum class PathComponent : std::uint8_t { anchor, incoming_handle, outgoing_handle };

struct PathComponentRef final {
  Uuid owner;
  Uuid contour;
  Uuid anchor;
  PathComponent component{PathComponent::anchor};
  friend bool operator==(const PathComponentRef&, const PathComponentRef&) = default;
};

struct PathComponentMove final {
  PathComponentRef target;
  Point local_position{};
};

// A point or handle end of a 3D Spline placed at a position in the spline's local 3D.
struct Spline3DPointMove final {
  PathComponentRef target;
  SpatialPoint local_position{};
};

struct PathAnchorOrdinal final {
  std::size_t contour{};
  std::size_t anchor{};
};

struct PencilSculptTarget final {
  Uuid path;
  Uuid contour;
  Uuid segment;
  double parameter{};
  friend bool operator==(const PencilSculptTarget&,
                         const PencilSculptTarget&) = default;
};

struct PencilStrokeStatus final {
  std::size_t sample_count{};
  double smoothing{50.0};
  bool close_path{};
  bool pressure_available{};
  friend bool operator==(const PencilStrokeStatus&,
                         const PencilStrokeStatus&) = default;
};

struct PenSession final {
  Uuid owner;
  Uuid contour;
  Uuid endpoint;
  // False appends in contour direction; true prepends before anchor zero.
  bool prepend{};
  // New paths track their authored bounds until the Pen session ends so their
  // initial transform pivot does not remain at the artboard origin.
  bool recenter_pivot{};
  friend bool operator==(const PenSession&, const PenSession&) = default;
};

enum class PathNodeAction : std::uint8_t {
  sharp, smooth, break_handles, link_handles, equal_handles,
  open_at_selected, reverse_subpath, add_after_selected,
  delete_selected, straighten_following_segment, unround_corner, restore_live_corner,
};

using PropertyValue = std::variant<double, bool, Color, Visibility, std::string, TextAlignment>;
struct PropertyEdit final {
  std::string id;
  PropertyValue value;
  PropertyEditMode mode{PropertyEditMode::absolute};
};

// A node of an Instance's source, edited as that Instance's override (INSTANCE-002).
struct ViewNodeRef final {
  Uuid instance;
  std::vector<Uuid> path;  // source nodes down to the node
  friend bool operator==(const ViewNodeRef&, const ViewNodeRef&) = default;
};

struct SelectionState final {
  std::vector<Uuid> ordered;
  std::optional<Uuid> primary;
  std::optional<Uuid> range_anchor;
  // Only in the inspected selection (EditorCore::inspected_selection): the selected
  // Instances seen at their sources' roots, whose nodes `ordered` then lists.
  std::vector<ViewNodeRef> view_nodes{};
  friend bool operator==(const SelectionState&, const SelectionState&) = default;
};

// Whether an inspected selection looks through Instances at their sources.
[[nodiscard]] inline bool view_node_selection(const SelectionState& selection) noexcept {
  return !selection.view_nodes.empty();
}

struct PropertyDescriptor final {
  std::string id;
  std::string label;
  PropertyType type{};
  std::size_t eligible{};
  std::size_t selected{};
  bool mixed{};
  std::optional<PropertyValue> common_value{};
  bool animatable{};
  std::size_t keyed{};
  friend bool operator==(const PropertyDescriptor&, const PropertyDescriptor&) = default;
};

// Inspector value of a descriptor value: enum indices map to choice values, other integers to numbers.
[[nodiscard]] std::optional<PropertyValue> presented_property_value(
    const PropertyDefinition& definition, const AnimationValue& value);

struct TextEditState final {
  Uuid owner;
  std::size_t anchor{};
  std::size_t caret{};
  TextStyleOverride typing;
  std::string composition;
  bool new_creation{};
  [[nodiscard]] std::size_t selection_start() const noexcept {
    return std::min(anchor, caret);
  }
  [[nodiscard]] std::size_t selection_end() const noexcept {
    return std::max(anchor, caret);
  }
};

struct FontFaceInfo final {
  std::string family;
  std::string style;
  std::uint16_t weight{400};
  std::uint16_t stretch{100};
  std::uint64_t fingerprint{};
  friend bool operator==(const FontFaceInfo&, const FontFaceInfo&) = default;
};

enum class FontBrowserStatus : std::uint8_t { ready, no_results, loading, error };
struct FontBrowserResult final {
  FontBrowserStatus status{FontBrowserStatus::ready};
  std::string query;
  std::string message;
  std::vector<FontFaceInfo> faces;
  bool manual_entry_available{};
};

}  // namespace vecto::core
