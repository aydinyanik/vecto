#pragma once
#include "vecto/core/particles_3d.hpp"
// Creation commands: objects, primitives, shapes, text objects, groups, deformers, generators,
// Booleans, Blends, Cloners and SVG import, inserted by the modifier-key hierarchy rules.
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
#include "vecto/geometry/pencil_fit.hpp"
#include "vecto/core/physics_force.hpp"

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

// Owned by Editor as `creation`; borrows the owning Editor, which outlives it.
class CreationCommands final {
 public:
  explicit CreationCommands(EditorCore& editor) noexcept : editor_(editor) {}
  CreationCommands(const CreationCommands&) = delete;
  CreationCommands& operator=(const CreationCommands&) = delete;
  ActionResult create_node(NodeKind kind, CreationMode mode, ConstraintKind constraint = ConstraintKind::hinge,
                           const ImageIntent* image = nullptr, ForceKind force = ForceKind::directional,
                           bool filter_layer = false, const PerspectiveIntent* perspective = nullptr,
                           const ArtboardCompositionIntent* composition = nullptr,
                           const CameraIntent* camera = nullptr, bool drawing_layer = false, bool bone = false,
                           const PlaneIntent* plane = nullptr, const AreaLightIntent* light = nullptr,
                           bool layer_3d = false, const PatternIntent* pattern = nullptr,
                           const LivePaintIntent* live_paint = nullptr, const DimensionIntent* dimension = nullptr, bool selection_object = false, const Particle3DIntent* particles_3d = nullptr,
                            const SelectionObjectIntent* selection_rules = nullptr,
                            const Parametric3DIntent* parametric_3d = nullptr);
  ActionResult create_primitive_3d(Parametric3DKind, CreationMode = CreationMode::selection_aware);
  ActionResult create_particles_3d(Particle3DRole, CreationMode = CreationMode::selection_aware);
  // A new Condition testing the property beside the selected Emitters, picked as their spawn Condition.
  ActionResult create_spawn_condition(Particle3DConditionProperty);
  ActionResult create_selection_object(CreationMode = CreationMode::selection_aware);
  ActionResult create_selection_object_from_selection();
  ActionResult create_dimension(const DimensionIntent&, CreationMode = CreationMode::selection_aware);
  ActionResult attach_dimension_point(const std::vector<Uuid>&, bool start, const PointAttachment&);
   ActionResult create_layer_3d(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_area_text(Point world_start, Point world_end);
  // Streams a direct-manipulation range edit into an active text-edit session;
  // history remains owned by that session rather than creating nested undo.
  ActionResult update_artistic_text_range(
      const Uuid& text, double start, double end,
      std::optional<bool> flip_direction = std::nullopt,
      std::optional<std::size_t> contour = std::nullopt,
      std::optional<double> normal_offset = std::nullopt);
  // Creates a normal editable Text node with an Artistic Text curve binding and
  // enters the same in-place Unicode editing session as the ordinary Text tool.
  ActionResult create_artistic_text(const Uuid& path, std::size_t contour,
                                    double normalized_start);
  ActionResult create_text(Point world_position);
  ActionResult create_fractal_curve(CreationMode mode = CreationMode::normal);
  ActionResult create_hypocycloid(CreationMode mode = CreationMode::normal);
  ActionResult create_lissajous(CreationMode mode = CreationMode::normal);
  ActionResult create_maurer_rose(CreationMode mode = CreationMode::normal);
  ActionResult create_rose(CreationMode mode = CreationMode::normal);
  ActionResult create_tetromino(CreationMode mode = CreationMode::normal);
  ActionResult create_grid(CreationMode mode = CreationMode::normal);
  ActionResult create_teardrop(CreationMode mode = CreationMode::normal);
  ActionResult create_crescent(CreationMode mode = CreationMode::normal);
  ActionResult create_cloud(CreationMode mode = CreationMode::normal);
  ActionResult create_heart(CreationMode mode = CreationMode::normal);
  ActionResult create_speech_bubble(CreationMode mode = CreationMode::normal);
  ActionResult create_parallelogram(CreationMode mode = CreationMode::normal);
  ActionResult create_trapezoid(CreationMode mode = CreationMode::normal);
  ActionResult create_gear(CreationMode mode = CreationMode::normal);
  ActionResult create_spiral(CreationMode mode = CreationMode::normal);
  ActionResult create_cross(CreationMode mode = CreationMode::normal);
  ActionResult create_capsule(CreationMode mode = CreationMode::normal);
  ActionResult create_arrow(CreationMode mode = CreationMode::normal);
  ActionResult create_line(CreationMode mode = CreationMode::normal);
  ActionResult create_donut(CreationMode mode = CreationMode::normal);
  ActionResult create_polygon(CreationMode mode = CreationMode::normal);
  ActionResult create_star(CreationMode mode = CreationMode::normal);
  ActionResult create_pie(CreationMode mode = CreationMode::normal);
  ActionResult create_arc(CreationMode mode = CreationMode::normal);
  ActionResult create_circle(CreationMode mode = CreationMode::normal);
  ActionResult create_generate(
      GenerateModifierKind kind, CreationMode mode = CreationMode::selection_aware,
      bool particle_starter = false);
  ActionResult create_connect_nearest(
      CreationMode mode = CreationMode::selection_aware);
  ActionResult create_cloner(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_blend(CreationMode mode = CreationMode::selection_aware);
  [[nodiscard]] bool boolean_operation_eligible() const;
  // When called inside a freshly begun transaction this streams a structural
  // Boolean preview; commit/cancel then confirms or restores the source roots.
  ActionResult create_boolean(
      CreationMode mode = CreationMode::selection_aware,
      BooleanMode boolean_mode = BooleanMode::union_);
  ActionResult create_deformer(
      DeformerKind kind, CreationMode mode = CreationMode::selection_aware);
  ActionResult create_bulge_pinch(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_curl(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_spline(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_noise(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_grid_warp(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_perspective(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_envelope(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_taper(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_twist(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_wave(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_bend(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_instance();
  // Explicit-target form of create_instance (automation): linked Instances of the targets' roots.
  ActionResult create_instances(const std::vector<Uuid>& ids, std::optional<Uuid> primary);
  ActionResult create_filter_layer(CreationMode mode = CreationMode::selection_aware);
  // Wraps the selection; the cell starts at the selection's evaluated size.
  ActionResult create_pattern(CreationMode mode = CreationMode::selection_aware);
  // Live Paint (docs/features/fill.md): a group whose children are line art and
  // whose faces take fills; by default it wraps the selection.
  ActionResult create_live_paint(CreationMode mode = CreationMode::selection_aware);
  ActionResult edit_layout(LayoutEditAction action, std::string_view variant = {},
                           std::string_view name = {});
  ActionResult create_group(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_point_cloud(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_editable_point_cloud(const Uuid& generator);
  ActionResult create_point_generator(CreationMode mode = CreationMode::selection_aware);
  ActionResult update_primitive_creation(Point world_end, bool constrain = false, bool from_center = false);
  ActionResult begin_primitive_creation(NodeKind kind, Point world_start);
  ActionResult create_rectangle(CreationMode mode = CreationMode::normal);
  ActionResult import_svg(const application::SvgArtwork& artwork, bool new_artboard = false, CreationMode mode = CreationMode::normal,
                          std::string label = "Import SVG");
  // PASS-001: adds one Render Passes group per insertion root of the selection and selects
  // them, without history; ImageCommands::place_images stages it inside Place's one step.
  ActionResult stage_render_passes(const RenderPassPlacement& placement, CreationMode mode = CreationMode::normal);
  // Beauty Pass Only (PASS-001): each Render Passes group becomes one image of the named
  // pass at the group's place, transform, opacity, blend mode and visibility; one step.
  ActionResult use_single_render_pass(const std::vector<std::pair<Uuid, std::string>>& groups);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
