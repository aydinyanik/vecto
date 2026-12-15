#pragma once
// Document session state owned by the Editor: the open document and its file, the selection
// and subselections, the active artboard, undo/redo and render-settings history, the active
// edit transaction and the text edit. History snapshots also capture tool session state.
#include "vecto/core/document.hpp"
#include "vecto/core/audio_fx.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/point_selection_tag.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

struct SwatchLibraryEdit;
enum class EvaluationQuality : std::uint8_t;

struct SnapshotState {
  SelectionState selection;
  std::optional<EffectSelection> selected_effect;
  std::vector<PathComponentRef> path_components;
  std::optional<PathComponentRef> primary_path_component;
  std::optional<PenSession> pen_session;
  bool pen_active{};
  bool pencil_active{};
  TimelineSelection timeline_selection;
  std::optional<PointSelectionTagRef> selected_point_tag;
  bool point_tag_editing{};
  CanvasWidgetMode widget_mode{CanvasWidgetMode::transform_box};
  PixelSelectionState pixel_selection;
  std::vector<Uuid> selected_constraint_tags;
  std::vector<AudioFxSelection> selected_audio_fx;
};
struct Snapshot final : SnapshotState {
  Document document;
};
// Transactions own mutable snapshots; history shares equal, immutable intent.
// Selection-only entries omit documents and replay without reevaluation.
struct HistorySnapshot final : SnapshotState {
  std::shared_ptr<const Document> document;
  std::uint64_t render_epoch{}; // Render-settings log epoch `document` includes.
};
struct HistoryEntry final {
  std::string label; HistorySnapshot before; HistorySnapshot after;
  std::vector<Uuid> output_artboards{}; // Narrow nonvisual replay; preserve navigation/caches.
  std::optional<Uuid> page_settings_artboard{}; // Unit/print-only replay is also nonvisual.
  bool selection_only{};
  std::shared_ptr<const SwatchLibraryEdit> library_edit{}; // SWATCH-003 library side.
  std::shared_ptr<const AssetLibraryEdit> asset_library_edit{};
};
struct RenderSettingsEdit final {
  std::vector<ArtboardIntent> before, after;
};
// Private Editor gesture state; authoritative baselines use the shared Snapshot.
struct Transaction final {
  std::string label;
  Snapshot before;
  std::vector<Uuid> captured_targets;
  // Drag-copy calculations use created objects, but undo/cancel predates creation.
  std::optional<Snapshot> history_before;
  std::optional<TimelineSelection> key_selection{};
  bool explicit_key_targets{};
  // Unmoved companion keys retain their preview identities across pointer samples.
  std::optional<Document> position_key_seed{};
  struct HierarchyStroke {
    HierarchyStateControl control;
    bool enabled{};
    Visibility visibility{};
    LockScopes locks{};
  };
  std::optional<HierarchyStroke> hierarchy_stroke{};
  bool artboard_background{};
  struct PrimitiveCreation {
    Point start; // Active-artboard local coordinates, fixed for this gesture.
    Rect source_bounds;
  };
  std::optional<PrimitiveCreation> primitive_creation{};
  // Successful position operations advance this marker; intervening mutations
  // and non-position property operations disqualify the gesture.
  std::optional<std::uint64_t> position_revision{};
  bool position_feedback_excluded{};
  // Paint Layer strokes keep the frame's quality through the gesture and its commit, so
  // unrelated layers stay cached instead of re-evaluating at Interactive and back.
  std::optional<EvaluationQuality> kept_quality{};
  std::optional<TextStyleOverride> typing_before{};
  // Press-time pose sampled from `before` at the keyed frame, reused by pointer moves.
  std::optional<std::pair<double, FrameDocument>> sampled_before{};
  // Colors of the latest color edit; added to Recent only when the gesture commits.
  std::vector<Color> recent_colors{};
  // The gesture skipped a Solved Camera channel and said so (solved_channel_edits.hpp): once per gesture.
  bool solved_skip_noted{};
  // 3D Rotate and Scale (CameraCommands::stream_spatial_transform): per target, the Euler angles
  // of the latest sample (the next sample's continuity hint) and the channels it has edited.
  struct SpatialTransformSample {
    Uuid owner;
    std::array<double, 3> euler{};
    unsigned edited{};
  };
  std::vector<SpatialTransformSample> spatial_samples{};
  // Keep Children in Place (Move/Rotate/Scale): the unselected children of the moved roots and
  // their gesture-start world placement and rotation (held_children.hpp). Unset: children follow.
  struct HeldChild {
    Uuid id;
    AffineTransform world{};
    double rotation{};
  };
  std::optional<std::vector<HeldChild>> held_children{};
};

struct DocumentSession final {
  explicit DocumentSession(Document initial) : document(std::move(initial)) {}
  Document document;
  Document saved_document{false};
  // Data Source tables (data-sources.md 3.2): session runtime state, never part of Document.
  DataTableStore data_tables;
  DocumentViewSettings view_settings;
  DocumentViewSettings saved_view_settings;
  TransparencyBackground default_transparency_background{TransparencyBackground::checkerboard_dark};
  std::optional<std::filesystem::path> path;
  bool document_open{true};
  std::uint64_t document_session_generation{1};
  std::uint64_t document_restore_generation{};
  SelectionState selection;
  std::uint64_t selection_intent_generation{};
  std::vector<AudioFxSelection> selected_audio_fx;
  PixelSelectionState pixel_selection;
  std::optional<EffectSelection> selected_effect;
  // Graph nodes whose settings Attributes shows; cleared with selected_effect.
  std::optional<GraphNodeSelection> selected_graph_nodes;
  std::vector<PathComponentRef> path_components;
  std::optional<PathComponentRef> primary_path_component;
  std::optional<PointSelectionTagRef> selected_point_tag;
  bool point_tag_editing{};
  // Selected constraint tags; active while their owners are selected.
  std::vector<Uuid> selected_constraint_tags;
  std::optional<AppearanceEntrySelection> freeform_point_entry;
  std::vector<Uuid> freeform_point_selection;
  Uuid active_artboard_id;
  std::size_t active_artboard_index_hint{};
  std::vector<HistoryEntry> undo;
  std::vector<HistoryEntry> redo;
  std::uint64_t history_revision{};
  std::uint64_t undo_count{}, redo_count{};  // Undo and Redo steps taken
  std::vector<RenderSettingsEdit> render_settings_undo;
  std::vector<RenderSettingsEdit> render_settings_redo;
  // Render-settings edits not yet replayed into older history snapshots (see Editor).
  std::vector<RenderSettingsEdit> render_rebase_log;
  std::uint64_t render_rebase_base{};  // Epoch of render_rebase_log.front().
  std::optional<Transaction> transaction;
  // SWATCH-001: a forced copy (Alt / Plain apply) makes linked targets unique first.
  bool swatch_force_local{};
  std::optional<TextEditState> text_edit;
  std::optional<Snapshot> text_edit_start;
  // INSTANCE-002: the displayed frame with the selected view nodes' overrides written
  // in, shown while view nodes are selected; one object rebuilt in place.
  mutable Document view_document{false};
  mutable const Document* view_document_frame{};
  mutable std::uint64_t view_document_revision{};
  mutable SelectionState view_document_selection;
  // A message for the user about an edit the editor undid (SessionCommands::take_notice).
  std::string notice;
  // The selection the inspector shows, derived from `selection` (EditorCore::inspected_selection).
  mutable SelectionState inspected_selection;
  mutable SelectionState inspected_for;
  mutable std::uint64_t inspected_revision{~std::uint64_t{}};
};

}  // namespace vecto::core
