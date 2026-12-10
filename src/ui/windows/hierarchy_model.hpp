#pragma once

#include "hierarchy_tree_style.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/image_defects.hpp"
#include "vecto/core/editor_changes.hpp"

#include <QtCore/QAbstractItemModel>
#include <QtCore/QSet>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

enum class HierarchyRowKind : std::uint8_t {
  artboard,
  object,
  attachment_tag,
  point_selection_tag,
  selection_set_output,
  member_selection_set,
  style_tag,
  appearance_entry,
  appearance_effect,
  appearance_add_effect,
  appearance_warning,
  node_graph,
  constraint_tag,
  material_tag,
  audio_fx_tag,
  audio_fx_effect,
  audio_fx_add_effect,
  repeat_add_step,
  fx_add_step,
  particle_actions,
  particle_emitter,
};

// Artboard and object rows: they own the tag rows below them.
inline bool hierarchy_owner_kind(HierarchyRowKind kind) {
  return kind == HierarchyRowKind::artboard || kind == HierarchyRowKind::object;
}

// A row's identity and the document handles its values are read from. Rows
// hold no copies of document values; data() computes them on demand.
struct HierarchyRowKey {
  HierarchyRowKind kind{HierarchyRowKind::object};
  // Artboard, node, tag, entry, effect or graph id; for add rows the stack
  // (style tag or effect group) the row adds to.
  core::Uuid id;
  // Object row that owns a tag row.
  core::Uuid owner;
  // Style tag of an appearance row (the row's style id role).
  core::Uuid style;
  // Style definition of an effect or a group's add row.
  core::Uuid definition;
  // Selection set key.
  std::string key;

  [[nodiscard]] bool same_row(const HierarchyRowKey& other) const noexcept {
    return kind == other.kind && id == other.id && key == other.key;
  }
};

// Display values of one row, computed from the document when first read.
struct HierarchyRowValues {
  Qt::ItemFlags flags{Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsDragEnabled |
                      Qt::ItemIsDropEnabled};
  std::vector<std::pair<int, QVariant>> roles;
  // The values also read other rows' objects or the sampled frame, so any
  // document or time change may change them.
  bool shared{};

  void set(int role, QVariant value);
  [[nodiscard]] QVariant value(int role) const;
};

struct HierarchyRow {
  HierarchyRowKey key;
  HierarchyRow* parent{};
  int row{};
  std::vector<std::unique_ptr<HierarchyRow>> children;
  mutable std::optional<HierarchyRowValues> values;
  // The values generation `values` was computed in.
  mutable std::uint64_t generation{};
  bool drag_source{};
  // The syncs that created and last placed this row.
  std::uint64_t created{};
  std::uint64_t placed{};
};

// Tag focus of the Object Manager, shown on the focused owner's row.
struct HierarchyTagState {
  QString owner;
  HierarchyTagFocus tag{HierarchyTagFocus::none};
  QString style;
  QString graph_owner;
  QString graph;
  // Collapsed tag stacks: style tag ids and node-row keys.
  QSet<QString> collapsed;
};

// The Object Manager rows over the document. Each row is a document handle;
// sync() turns editor changes into row inserts, moves and removals, and
// dataChanged for the rows whose values changed.
class HierarchyModel final : public QAbstractItemModel {
 public:
  explicit HierarchyModel(const core::EditorServices& editor, QObject* parent = nullptr);
  ~HierarchyModel() override;

  struct SyncResult {
    bool topology{};
    // Rows created by the sync, for the view's initial expansion and hiding.
    std::vector<QPersistentModelIndex> created;
    // Rows moved to another parent or whose stack changed: their hiding.
    std::vector<QPersistentModelIndex> placed;
  };
  // Applies the changes since the previous sync to the rows of the changed
  // owners only. `preview` refreshes values and leaves the rows to the next
  // full sync (a value preview never changes rows).
  SyncResult sync(const core::EditorChangeSet& changes, bool preview = false);
  // Request a full in-place reconcile on the next sync (preserves row identity).
  void refresh_all();
  bool set_package_scope(std::optional<core::Uuid> owner);
  [[nodiscard]] const std::optional<core::Uuid>& package_scope() const noexcept { return package_scope_; }

  // The artboard or object row for a document id.
  [[nodiscard]] QModelIndex rowIndex(const core::Uuid& id) const;
  [[nodiscard]] const HierarchyRowKey* rowKey(const QModelIndex& index) const;
  // Whether the view hides this row (a collapsed tag stack on its owner).
  [[nodiscard]] bool tagRowHidden(const QModelIndex& index) const;
  // Whether a new row starts expanded.
  [[nodiscard]] bool initiallyExpanded(const QModelIndex& index) const;

  // The view's expanded and hidden rows, which the branch-line roles follow.
  void setViewState(std::function<bool(const QModelIndex&)> expanded,
                    std::function<bool(int, const QModelIndex&)> hidden) {
    expanded_ = std::move(expanded);
    hidden_ = std::move(hidden);
  }
  [[nodiscard]] const HierarchyTagState& tagState() const noexcept { return tags_; }
  void setTagState(HierarchyTagState state);
  void setWarning(std::optional<core::EvaluationWarning> warning);
  // Image rows whose frames hold NaN/Inf pixels that no NaN Cleanup repairs show a warning.
  void setImageDefects(std::vector<core::ImageDefects> defects);
  // Recomputes one row's values from the document.
  void refresh(const QModelIndex& row);
  [[nodiscard]] const std::optional<core::EvaluationWarning>& warning() const noexcept { return warning_; }

  [[nodiscard]] QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
  [[nodiscard]] QModelIndex parent(const QModelIndex& child) const override;
  [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
  [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
  [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
  [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
  [[nodiscard]] Qt::DropActions supportedDragActions() const override;
  [[nodiscard]] Qt::DropActions supportedDropActions() const override;

 private:
  struct Reconcile;

  [[nodiscard]] HierarchyRow* row_of(const QModelIndex& index) const;
  [[nodiscard]] QModelIndex index_of(const HierarchyRow& row) const;
  [[nodiscard]] const HierarchyRowValues& values_of(const HierarchyRow& row) const;
  [[nodiscard]] bool tag_hidden(const HierarchyRow& row) const;
  [[nodiscard]] bool view_hidden(const HierarchyRow& row) const;
  [[nodiscard]] int depth(const HierarchyRow& row) const;
  [[nodiscard]] bool has_visible_child(const HierarchyRow& row) const;
  [[nodiscard]] bool has_next_visible(const HierarchyRow& row) const;
  [[nodiscard]] QString style_key(const HierarchyRow& row) const;
  using PointTagState = std::optional<std::tuple<core::Uuid, core::Uuid, bool>>;
  [[nodiscard]] PointTagState point_tag_state() const;
  [[nodiscard]] HierarchyRow* owner_row(const core::Uuid& id) const;
  void rebuild();
  [[nodiscard]] std::vector<HierarchyRowKey> child_keys(const HierarchyRow&) const;
  void reconcile(HierarchyRow& parent, Reconcile& state, bool deep);
  void reconcile_owners(std::vector<HierarchyRow*> targets, Reconcile& state);
  void affected_owners(const core::EditorChangeSet& changes, std::unordered_set<const HierarchyRow*>& rows) const;
  // Whether a changed node now sits under one of its own descendant rows (a reversed Bone
  // chain): row moves cannot express that, so the model rebuilds.
  [[nodiscard]] bool inverted(const core::EditorChangeSet& changes) const;
  // Recomputes values when next read and reports the rows as changed.
  void refresh_rows(std::vector<const HierarchyRow*> rows);
  void collect_owner(const HierarchyRow& owner, std::vector<const HierarchyRow*>& rows) const;
  void collect_point_tag(const PointTagState& tag, std::vector<const HierarchyRow*>& rows) const;
  void invalidate_all();
  void forget(HierarchyRow& row);

  const core::EditorServices& editor_;
  std::unique_ptr<HierarchyRow> root_;
  std::optional<core::Uuid> package_scope_;
  std::uint64_t package_session_{};
  std::uint64_t sync_{};
  std::uint64_t generation_{1};
  // Rows whose computed values are shared (HierarchyRowValues::shared).
  mutable std::unordered_set<const HierarchyRow*> shared_rows_;
  // Owners a value preview changed, reconciled by the next full sync.
  std::unordered_set<core::Uuid> deferred_;
  bool deferred_all_{};
  std::unordered_map<core::Uuid, HierarchyRow*> rows_by_id_;
  HierarchyTagState tags_;
  std::optional<core::EvaluationWarning> warning_;
  std::vector<core::ImageDefects> defects_;
  [[nodiscard]] QString defect_text(const core::Uuid& owner) const;
  std::function<bool(const QModelIndex&)> expanded_;
  std::function<bool(int, const QModelIndex&)> hidden_;
  // The active point selection tag (owner, tag) and whether it is being
  // edited: session state shown on its row that the change set does not cover.
  PointTagState point_tag_;
};

// Desired children of a row, in display order (hierarchy_model_rows.cpp).
std::vector<HierarchyRowKey> hierarchy_child_keys(const core::EditorServices& editor,
                                                  const HierarchyRow& parent);
HierarchyRowValues hierarchy_row_values(const core::EditorServices& editor, const HierarchyRow& row);

}  // namespace vecto::ui::windows
