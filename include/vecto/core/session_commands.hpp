#pragma once
// Document session commands: the open document, its file (new, open, save, close), dirty state, the
// selection and subselections, the active artboard, transactions and undo/redo.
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
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

struct ProjectSaveSnapshot final {
  Document document;
  Document authored;
  DocumentViewSettings view;
  std::uint64_t generation{};
};

// Owned by Editor as `session`; borrows the owning Editor, which outlives it.
class SessionCommands final {
 public:
  explicit SessionCommands(EditorCore& editor) noexcept : editor_(editor) {}
  SessionCommands(const SessionCommands&) = delete;
  SessionCommands& operator=(const SessionCommands&) = delete;
  ActionResult close(CloseChoice choice,
                     const std::optional<std::filesystem::path>& save_path = std::nullopt);
  ActionResult open(const std::filesystem::path& path, bool as_template = false);
  ActionResult save(const std::filesystem::path& path, ProjectStorage storage = ProjectStorage::preserve);
  [[nodiscard]] ProjectSaveSnapshot prepare_save() const;
  ActionResult finish_save(const std::filesystem::path& path, const ProjectSaveSnapshot& snapshot);
  ActionResult redo();
  ActionResult undo();
  ActionResult cancel_transaction();
  ActionResult commit_transaction(bool evaluate_after_commit = true);
  // Transactions evaluate at Interactive quality; `keep_quality` keeps the current one
  // through the gesture and its commit/cancel (Paint Layer strokes). A transaction whose
  // targets nothing reads (unrendered_objects.hpp) keeps it as well.
  ActionResult begin_transaction(std::string label, bool keep_quality = false);
  // begin_transaction over explicit targets instead of the selection (automation).
  ActionResult begin_target_transaction(std::string label, std::vector<Uuid> targets);
  // An edit transaction over the active artboard's own settings (Artboard Manager
  // pages such as the 3D page), which needs no selection; it captures no targets.
  ActionResult begin_artboard_transaction(std::string label);
  ActionResult select_effect(std::optional<EffectSelection> effect);
  // Shows the settings of geometry or value nodes of one graph in Attributes (MAT-010);
  // empty clears it. Selects the graph's owner when it is not the primary selection.
  ActionResult select_graph_nodes(std::optional<GraphNodeSelection> nodes);
  ActionResult clear_selection();
  ActionResult select(const Uuid& id, SelectionGesture gesture);
  ActionResult set_selection(std::vector<Uuid> ids, std::optional<Uuid> primary = std::nullopt,
                             bool record_history = true);
  ActionResult set_selection(std::optional<Uuid> id);
  ActionResult new_document();
  [[nodiscard]] TransparencyBackground transparency_background() const noexcept;
  ActionResult set_transparency_background(TransparencyBackground value);
  // Restores the application preference without changing a document's saved choice.
  void set_default_transparency_background(TransparencyBackground value) noexcept;
  [[nodiscard]] const ObjectManagerViewSettings& object_manager_view_settings() const noexcept;
  // File view metadata: these edits do not evaluate artwork or enter undo history.
  void set_object_manager_row_collapsed(std::string key, bool collapsed);
  void set_object_manager_collapsed_tags(std::set<std::string> keys);
  // The 3D Preview's view, saved with the file; empty until the preview stores one.
  [[nodiscard]] const std::optional<MaterialPreviewViewSettings>& material_preview_view_settings() const noexcept;
  void set_material_preview_view_settings(MaterialPreviewViewSettings settings);
  [[nodiscard]] const std::optional<TextEditState>& text_edit() const noexcept;
  [[nodiscard]] const Uuid& active_artboard_id() const noexcept;
  [[nodiscard]] std::uint64_t document_session_generation() const noexcept;
  [[nodiscard]] bool document_open() const noexcept;
  [[nodiscard]] std::size_t redo_size() const noexcept;
  [[nodiscard]] std::size_t undo_size() const noexcept;
  // Label of the step Undo would revert; empty without one.
  [[nodiscard]] std::string_view undo_label() const noexcept;
  // Changes with every history step, undo, redo, open and close, also at the history limit.
  [[nodiscard]] std::uint64_t history_revision() const noexcept;
  // Undo and Redo steps taken so far; other history changes leave them alone.
  [[nodiscard]] std::uint64_t undo_count() const noexcept;
  [[nodiscard]] std::uint64_t redo_count() const noexcept;
  [[nodiscard]] bool transaction_active() const noexcept;
  [[nodiscard]] bool dirty() const;
  [[nodiscard]] const std::optional<PathComponentRef>& primary_path_component() const noexcept;
  [[nodiscard]] const std::vector<PathComponentRef>& selected_path_components() const noexcept;
  [[nodiscard]] const std::optional<EffectSelection>& selected_effect() const noexcept;
  [[nodiscard]] const std::optional<GraphNodeSelection>& selected_graph_nodes() const noexcept;
  // Counts restored document snapshots (undo, redo, cancel), which leave the
  // revision lineage a change log describes.
  [[nodiscard]] std::uint64_t document_restore_generation() const noexcept;
  // Transient selection intent, including reselection of the same primary.
  [[nodiscard]] std::uint64_t selection_intent_generation() const noexcept;
  [[nodiscard]] const SelectionState& selection() const noexcept;
  // What the inspector shows: a selection of Instances is seen at their sources'
  // roots, carrying their view nodes (INSTANCE-002); otherwise selection().
  [[nodiscard]] const SelectionState& inspected_selection() const;
  // A message about an edit the editor undid since the last call, for the status bar.
  [[nodiscard]] std::string take_notice();
  // The adopted frame's sampled intent (UI drawing: never waits; may trail a pending evaluation).
  [[nodiscard]] const Document& displayed_document() const noexcept;
  // The sampled intent of the latest request: waits for a pending evaluation (edit logic).
  [[nodiscard]] const Document& evaluated_document() const;
  [[nodiscard]] const Document& document() const noexcept;
 private:
  ActionResult open_transaction(std::string label, std::vector<Uuid> targets, bool keep_quality = false);
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
