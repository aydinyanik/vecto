#pragma once
// Hierarchy commands: delete, duplicate and paste, moves and reparenting, linked instances, renaming,
// visibility, enabling and locks, hierarchy state strokes, modifier release and collapse.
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

enum class TextCurveSplit : std::uint8_t { runs, glyphs };

// Owned by Editor as `hierarchy`; borrows the owning Editor, which outlives it.
class HierarchyCommands final {
 public:
  explicit HierarchyCommands(EditorCore& editor) noexcept : editor_(editor) {}
  HierarchyCommands(const HierarchyCommands&) = delete;
  HierarchyCommands& operator=(const HierarchyCommands&) = delete;
  // UI supplies a transient, synchronous pre-commit choice; headless callers use
  // Preserve Current. No choice is remembered or included in document/history.
  std::function<std::optional<HierarchyAnimationMode>(const HierarchyAnimationChoices&)>
      hierarchy_animation_prompt;
  ActionResult release_selected_modifiers(bool preserve_animation);
  [[nodiscard]] bool selection_has_releasable_modifiers() const;
  [[nodiscard]] bool selection_release_has_animation() const;
  // Cheap structural eligibility only; collapse_selection reports sampled-output
  // limitations explicitly and never partially changes a multi-selection.
  [[nodiscard]] bool selection_can_collapse() const;
  // Glyphs splits each Text into one curve per glyph instead of one per paint run.
  ActionResult collapse_selection(TextCurveSplit split = TextCurveSplit::runs);
  // Collapses `roots` of `candidate` at the current frame without history or
  // selection changes, so a larger command can build on the converted curves.
  ActionResult collapse_into(Document& candidate, const std::vector<Uuid>& roots,
                             TextCurveSplit split = TextCurveSplit::runs);
  ActionResult set_selection_lock(LockScope scope, bool enabled);
  ActionResult set_selection_locks(LockScopes value);
  bool hierarchy_state_stroke_active() const noexcept;
  ActionResult stream_hierarchy_state_stroke(const std::vector<Uuid>& ids);
  ActionResult begin_hierarchy_state_stroke(const Uuid& initial, HierarchyStateControl control);
  ActionResult set_node_enabled(const Uuid& id, bool enabled);
  ActionResult set_selection_visibility(Visibility value);
  ActionResult rename_object(const Uuid& id, std::string name);
  ActionResult rename_selection(std::string name);
  ActionResult make_instance_master(const Uuid& instance);
  // INSTANCE-002 fields of view nodes follow their master until localized: Localize
  // stores the value each shows now as the Instance's own. The resets relink the view
  // nodes' `properties` (every property when empty), every field of the Instances, or
  // only their dormant overrides.
  ActionResult localize_instance_fields(const std::vector<ViewNodeRef>& nodes,
                                        const std::vector<std::string>& properties);
  ActionResult reset_instance_overrides(const std::vector<ViewNodeRef>& nodes,
                                        const std::vector<std::string>& properties = {});
  ActionResult reset_all_instance_overrides(const std::vector<Uuid>& instances);
  ActionResult clear_inactive_instance_overrides(const std::vector<Uuid>& instances);
  ActionResult set_instance_reference(const std::vector<Uuid>& instances,
                                      const Uuid& source);
  // Begins one canvas gesture transaction whose cancel/undo baseline predates
  // the copy/instance creation. Subsequent stream_move calls move the copies.
  ActionResult begin_drag_copy(bool linked);
  ActionResult create_linked_instances(
      const std::vector<Uuid>& ids, const HierarchyTarget& target);
  ActionResult duplicate_hierarchy(const std::vector<Uuid>& ids,
                                   const HierarchyTarget& target,
                                   std::string label = "Duplicate Hierarchy", bool link_audio_chains = false);
  ActionResult finish_move_to_artboard(const Uuid& destination);
  ActionResult move_hierarchy(const std::vector<Uuid>& ids, const HierarchyTarget& target);
  ActionResult move_selection(Point destination);
  ActionResult set_object_compositing(
      const std::vector<Uuid>& objects, std::optional<double> opacity,
      std::optional<BlendMode> blend_mode,
      std::string label = "Set Object Compositing");
  ActionResult paste_hierarchy(const std::vector<Uuid>& source_ids);
  ActionResult paste_hierarchy(const Document& source, const std::vector<Uuid>& source_ids);
  ActionResult duplicate_selection();
  ActionResult delete_selection();
  // Explicit-target forms of the selection commands above (automation); the selection
  // commands delegate to them with the current selection.
  ActionResult duplicate_objects(const std::vector<Uuid>& ids, std::optional<Uuid> primary);
  ActionResult delete_nodes(const std::vector<Uuid>& ids);
  ActionResult rename_nodes(const std::vector<Uuid>& ids, std::string name);
  ActionResult set_nodes_enabled(const std::vector<Uuid>& ids, bool enabled);
  ActionResult set_target_visibility(const std::vector<Uuid>& ids, Visibility value);
  // Sets the scopes in `mask` to their bits in `value`, keeping each target's other scopes.
  ActionResult set_target_locks(const std::vector<Uuid>& ids, LockScopes mask, LockScopes value,
                                std::string label = "Set Lock");
  bool stage_hierarchy_move(Document&, const std::vector<Uuid>&, const HierarchyTarget&, bool new_parent = false, bool completed_gesture = false);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
