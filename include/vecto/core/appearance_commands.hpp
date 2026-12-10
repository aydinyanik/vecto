#pragma once
// Appearance commands: appearance entries, fills and strokes, materials, linear, radial, freeform and
// path gradients and their stops.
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

// Owned by Editor as `appearance`; borrows the owning Editor, which outlives it.
class AppearanceCommands final {
 public:
  explicit AppearanceCommands(EditorCore& editor) noexcept : editor_(editor) {}
  AppearanceCommands(const AppearanceCommands&) = delete;
  AppearanceCommands& operator=(const AppearanceCommands&) = delete;
  ActionResult add_freeform_gradient_point(const AppearanceEntrySelection&, Point, Color, double opacity = 1.0);
  ActionResult clone_freeform_gradient_point(const AppearanceEntrySelection&, const Uuid&);
  ActionResult delete_freeform_gradient_points(const AppearanceEntrySelection&, const std::vector<Uuid>&);
  // Only the named channels are edited; sampled companion values never become base intent.
  ActionResult edit_freeform_gradient_points(const AppearanceEntrySelection&,
      const std::vector<FreeformGradientPoint>&, std::string_view field);
  [[nodiscard]] const std::vector<Uuid>& selected_freeform_points(const AppearanceEntrySelection& entry) const;
  void select_freeform_points(const AppearanceEntrySelection& entry, std::vector<Uuid> points);
  ActionResult set_sampled_path_gradient(
      const AppearanceEntrySelection& entry,
      const std::vector<GradientSample>& samples, std::size_t color_count);
  ActionResult arrange_path_gradient_stops(
      const AppearanceEntrySelection& entry, GradientStopArrangement arrangement);
  ActionResult set_path_gradient_mapping(
      const AppearanceEntrySelection& entry,
      const AffineTransform& mapping);
  ActionResult set_path_gradient_extend(
      const std::vector<AppearanceEntrySelection>& entries,
      GradientExtendMode extend);
  ActionResult reverse_path_gradients(
      const std::vector<AppearanceEntrySelection>& entries, std::optional<bool> value = std::nullopt);
  ActionResult set_path_gradient_stop_colors(
      const std::vector<PathGradientStopSelection>& stops, Color color);
  ActionResult move_path_gradient_stops(
      const std::vector<PathGradientStopSelection>& stops, double position);
  ActionResult delete_path_gradient_stops(
      const std::vector<PathGradientStopSelection>& stops);
  ActionResult add_path_gradient_stop(const AppearanceEntrySelection& entry,
                                      double position, Color color);
  ActionResult set_path_gradient_properties(
      const std::vector<AppearanceEntrySelection>& entries, const MaterialProperties& properties);
  ActionResult set_path_gradient_mode(
      const std::vector<AppearanceEntrySelection>& entries,
      PathGradientMode mode, bool create_if_missing = false);
  ActionResult set_path_length_material(
      const std::vector<AppearanceEntrySelection>& entries, bool enabled,
      PathGradientMode initial_mode = PathGradientMode::along_curve);
  ActionResult set_mapping_space(
      const std::vector<AppearanceEntrySelection>& entries, MappingSpace space);
  ActionResult set_sdf_source(
      const std::vector<AppearanceEntrySelection>& entries,
      std::optional<Uuid> source);
  // The Curvature Fill's own Source (empty: Self), keyable like the SDF source.
  ActionResult set_curvature_source(
      const std::vector<AppearanceEntrySelection>& entries,
      std::optional<Uuid> source);
  // The Thickness Fill's own Source (empty: Self), keyable like the SDF source.
  ActionResult set_thickness_source(
      const std::vector<AppearanceEntrySelection>& entries,
      std::optional<Uuid> source);
  // Curvature Fill Occluders list edits (structural, not animatable): add, remove or
  // replace one entry, or clear with `entry` and `replacement` both empty.
  ActionResult edit_curvature_occluders(
      const std::vector<AppearanceEntrySelection>& entries,
      std::optional<Uuid> entry, std::optional<Uuid> replacement);
  ActionResult set_pattern_source(
      const std::vector<AppearanceEntrySelection>& entries,
      std::optional<Uuid> source);
  ActionResult set_material_properties(
      const std::vector<AppearanceEntrySelection>& entries,
      const MaterialProperties& properties,
      std::string label = "Set Material Properties");
  ActionResult set_gradient_sample_cleanup(const AppearanceEntrySelection& entry,
                                           std::size_t color_count, bool path = false);
  ActionResult set_sampled_gradient(const AppearanceEntrySelection& entry,
                                    const std::vector<GradientSample>& samples,
                                    std::size_t color_count);
  ActionResult arrange_gradient_stops(const AppearanceEntrySelection& entry,
                                      GradientStopArrangement arrangement);
  ActionResult set_gradient_stop_color(const AppearanceEntrySelection& entry,
                                       const Uuid& stop, Color color);
  ActionResult set_gradient_value(const std::vector<AppearanceEntrySelection>& entries,
                                  const std::vector<GradientStop>& value, bool path = false);
  ActionResult edit_gradient_components(const std::vector<PathGradientStopSelection>&,
      AnimationValue, bool color, bool path);
  // A stop's section shape: `field` is "interpolation" (a choice name) or
  // "midpoint" (0.05-0.95), keyed like the other stop channels.
  ActionResult edit_gradient_stop_shape(const std::vector<PathGradientStopSelection>&,
      std::string_view field, AnimationValue value, bool path);
  ActionResult move_gradient_stop(const AppearanceEntrySelection& entry,
                                  const Uuid& stop, double offset);
  ActionResult delete_gradient_stop(const AppearanceEntrySelection& entry,
                                    const Uuid& stop);
  ActionResult add_gradient_stop(const AppearanceEntrySelection& entry,
                                 double offset, Color color);
  ActionResult set_fill_material_type(
      const std::vector<AppearanceEntrySelection>& entries, FillMaterialType type);
  ActionResult set_appearance_properties(
      const std::vector<AppearanceEntrySelection>& entries,
      const AppearanceProperties& properties,
      std::string label = "Set Appearance Properties");
  // `node`: a Rasterize or Set Appearance node of the owner's graphs, to apply to its
  // fills and strokes instead of the owner's.
  ActionResult apply_appearance_entry(const Uuid& owner,
                                      const AppearanceEntry& source,
                                      const Uuid& node = {});
  ActionResult move_appearance_entry(const AppearanceTarget& target,
                                     const Uuid& entry, std::size_t index);
  ActionResult delete_appearance_entry(const AppearanceTarget& target,
                                       const Uuid& entry);
  ActionResult expand_appearance_stroke(const AppearanceEntrySelection& selection);
  ActionResult duplicate_appearance_entry(
      const AppearanceTarget& target, const Uuid& entry,
      std::size_t index = static_cast<std::size_t>(-1));
  // `part` tags the entry for one part of a multi-part generator (AppearancePart).
  ActionResult add_appearance_entry(const AppearanceTarget& target,
                                    AppearanceEntryKind kind,
                                    std::size_t index = static_cast<std::size_t>(-1),
                                    AppearancePart part = AppearancePart::all);
 private:
  ActionResult set_material_source(const std::vector<AppearanceEntrySelection>& entries, std::optional<Uuid> source,
      std::string_view field, FillMaterialType type, std::string_view label);
  friend class Editor;
  friend class EditorCore;
  ActionResult arrange_gradient_components(const AppearanceEntrySelection&,
      GradientStopArrangement, bool path);
  ActionResult edit_gradient_ramp(const std::vector<AppearanceEntrySelection>&, bool path,
      std::string label, const std::function<bool(Document&)>& edit, bool offsets_only = false);
  EditorCore& editor_;
};

}  // namespace vecto::core
