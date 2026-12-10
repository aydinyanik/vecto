#pragma once
// Editor state and internal plumbing shared by the command areas: the document session, timeline
// and tool state, evaluation, snapshots, history and transactions. Only command implementations and
// the Editor include this; everything else uses EditorServices and the area headers.
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/timeline_session.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/document_session.hpp"
#include "vecto/core/evaluation_session.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"
#include "vecto/core/editor_services.hpp"

#include <filesystem>
#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace vecto::core {

class EditorCore : public EditorServices {
 public:
  EditorCore(EditorServices areas, Document document);
  EditorCore(const EditorCore&) = delete;
  EditorCore& operator=(const EditorCore&) = delete;
  static constexpr std::size_t history_limit = 128; // Undo and render-settings entries.

#include "vecto/core/editor_asset_api.inc"
  [[nodiscard]] Document document_for_save() const;

  // Internal to the command implementations.
  bool key_component_edits(Document& candidate, const std::vector<AnimationPropertyAddress>&);
#include "editor_history_state.inc"
#include "editor_transaction_state.inc"

  [[nodiscard]] ActionResult apply_edits(const std::vector<PropertyEdit>& edits,
                                         const std::vector<Uuid>& targets,
                                         const std::vector<std::vector<Uuid>>* per_edit_targets = nullptr,
                                         const std::vector<PathIntent>* path_shapes = nullptr);
  // INSTANCE-002 view nodes (instance_view_edits.cpp). A selection of Instances is
  // inspected through them: the inspector shows each source root's settings with the
  // Instance's localized values, while the Instances keep their own transform.
  [[nodiscard]] const SelectionState& inspected_selection() const;
  [[nodiscard]] bool view_selection() const { return !inspected_selection().view_nodes.empty(); }
  // Whether `property` is a source setting the selected Instances can localize.
  [[nodiscard]] bool view_property(std::string_view property) const;
  [[nodiscard]] bool view_edits(const std::vector<PropertyEdit>& edits) const;
  // The nodes an inspector field of `property` reads and keys.
  [[nodiscard]] std::vector<Uuid> inspected_targets(std::string_view property) const;
  // Source settings become the Instances' localized values; the rest edit the Instances.
  [[nodiscard]] ActionResult apply_view_node_edits(const std::vector<PropertyEdit>& edits);
  // Whether `id` is the source root a selected Instance is inspected at.
  [[nodiscard]] bool view_target(const Uuid& id) const;
  // Runs an ordinary setter on each selected Instance's source root holding that Instance's
  // values, and keeps what it changed of the localized settings as the Instance's own.
  [[nodiscard]] ActionResult edit_view_nodes(const std::function<ActionResult(const Uuid& target)>& setter);
  // Whether an edit since `before` changed the source of an Instance `before` selected.
  [[nodiscard]] bool view_source_changed(const Snapshot& before) const;
  // `shown` with the selected view nodes' overrides written in (DocumentSession::view_document).
  [[nodiscard]] const Document& view_document(const Document& shown) const;
  // Keys the selected view nodes' localized `properties` through their Instances' override tracks.
  [[nodiscard]] ActionResult view_key_command(const std::vector<std::string>& properties, ComponentKeyCommand command);
  bool view_scratch_edit_{};  // the ordinary setters run on a view node's scratch copy
  [[nodiscard]] ActionResult apply_world_transforms(
      const std::vector<Uuid>& roots,
      const std::vector<AffineTransform>& world_transforms);
  // `frame_document` is the evaluated document to read; null reads SessionCommands::evaluated_document().
  [[nodiscard]] std::vector<Uuid> eligible_targets(std::string_view property,
                                                   const std::vector<Uuid>& targets,
                                                   const Document* frame_document = nullptr) const;
  void evaluate();
  // The document evaluate() reads: an effect comparison's candidate or the motion audition's display.
  [[nodiscard]] const Document& evaluation_source() const noexcept;
  bool adopt_published_frame();
  [[nodiscard]] bool motion_audition_context_valid() const noexcept;
  [[nodiscard]] ActionResult structural_action(std::string label,
                                               const std::function<bool()>& mutation);
  void reset_session_artboard();
  void repair_session_artboard();
  void sync_animation_layer_view();
  void repair_selection();
  void repair_audio_fx_selection();

  TimelineSession timeline_;
  ToolSession tools_;
  DocumentSession session_;
  EvaluationSession evaluation_;
  void append_history(HistoryEntry entry); // Drops the oldest entries at history_limit.

 protected:
  ~EditorCore() = default;
};

}  // namespace vecto::core
