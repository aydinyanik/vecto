#pragma once
// Property commands: the inspector property summary, property edits and streams (multi-selection),
// animation property targets, moves, transforms and point cloud streams.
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

// Absolute edits for one owner in a captured multi-object gesture.
struct TargetPropertyEdits final {
  Uuid owner;
  std::vector<PropertyEdit> edits;
  std::optional<PathIntent> path_shape{};
};

// Owned by Editor as `properties`; borrows the owning Editor, which outlives it.
class PropertyCommands final {
 public:
  explicit PropertyCommands(EditorCore& editor) noexcept : editor_(editor) {}
  PropertyCommands(const PropertyCommands&) = delete;
  PropertyCommands& operator=(const PropertyCommands&) = delete;
  ActionResult transform_selection(const TransformIntent& delta,
                                   bool children_independently = false);
  ActionResult set_properties(const std::vector<PropertyEdit>& edits,
                              std::string label = "Set Properties");
  // set_properties on explicit targets instead of the selection (automation); Instance view
  // edits remain selection-only.
  ActionResult set_target_properties(const std::vector<PropertyEdit>& edits,
                                     const std::vector<Uuid>& targets, std::string label);
  ActionResult stream_point_cloud_points(
      const Uuid& id, std::vector<PointCloudPoint> points);
  ActionResult stream_point_cloud(const Uuid& id, PointCloudIntent replacement);
  ActionResult stream_move(Point position);
  ActionResult stream_target_properties(const std::vector<TargetPropertyEdits>& edits);
  ActionResult stream_properties(const std::vector<PropertyEdit>& edits);
  [[nodiscard]] std::vector<Uuid> animation_property_targets(std::string_view property) const;
  // Custom properties (custom_property.hpp) of the selection. Add gives every selected
  // object a property of `type` with one shared id and a name unused on all of them;
  // update replaces that property's definition (and clamps or remaps its value and
  // keys) wherever a selected object carries it; remove deletes it with its tracks.
  ActionResult add_custom_property(CustomPropertyType type);
  ActionResult update_custom_property(const CustomProperty& definition);
  ActionResult remove_custom_property(const Uuid& property);
  // Atomically replace the shared selected interface; preserve owner values and tracks.
  ActionResult replace_custom_interface(const std::vector<CustomProperty>& properties,
                                        const std::vector<CustomPropertyGroup>& groups,
                                        bool asset_interface = false);
  ActionResult unpack_preset(const Uuid& owner, const Uuid& placement);
  // The properties every selected object carries, in the primary object's order,
  // with the primary's definitions.
  [[nodiscard]] std::vector<CustomProperty> common_custom_properties() const;
  // The inspector summary of the catalog properties matching the search and
  // prefixes; properties with a descriptor read through it.
  [[nodiscard]] std::vector<PropertyDescriptor> common_properties(
      std::string_view search = {},
      std::span<const std::string_view> property_prefixes = {},
      const std::vector<Uuid>* explicit_targets = nullptr) const;
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
