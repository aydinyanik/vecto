#pragma once

#include "hierarchy_tree_style.hpp"
#include "hierarchy_drop_geometry.hpp"
#include "hierarchy_model.hpp"
#include "vecto/core/audio_fx.hpp"
#include <QtCore/QHash>
#include <QtCore/QSignalBlocker>
#include <QtCore/QSet>
#include <cstdint>
#include "appearance_drag_drop.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/evaluator.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QMimeData>
#include <QtCore/QPersistentModelIndex>
#include <QtCore/QTimer>
#include <QtCore/QtMath>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDrag>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDragLeaveEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QTreeView>
#include <QtWidgets/QScrollBar>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
class FilterLayerReachBracket;
class HierarchyFoldState;
class HierarchyFolding;

class HierarchyTree final : public QTreeView {
public:
  HierarchyTree(core::EditorServices &editor, std::function<void()> changed,
                std::function<void(QString)> failed, QWidget *parent = nullptr);

  // Syncs the rows with the editor changes since the previous sync. A value
  // preview keeps rows and selection; `reveal` expands to the selected objects.
  void syncRows(bool preview = false, bool reveal = false);
  [[nodiscard]] HierarchyModel& hierarchyModel() const noexcept { return *model_; }
  // The artboard or object row for an id, else the first row with that id.
  [[nodiscard]] QModelIndex rowIndex(const QString& id) const;
  // Selected rows in hierarchy order for commands issued by the desktop.
  [[nodiscard]] QModelIndexList selectedRowsInOrder() const;
  // The artboards whose rows are selected, in row order.
  [[nodiscard]] std::vector<core::Uuid> selectedArtboards() const;
  // The FX rows of the selection, in stack order.
  [[nodiscard]] std::vector<core::EffectSelection> selectedEffects() const;

  HierarchyFolding& folding() const noexcept { return *folding_; }
  bool stateStrokeActive() const;
  void cancelStateStroke();
  std::function<void(core::Uuid)> physicsTagActivated;
  std::function<void(core::Uuid)> customControlsActivated;
  std::function<void(core::NodeGraphRef, bool)> graphTagActivated;
  std::function<void(core::Uuid)> thumbnailActivated;
  // While true, object row thumbnails load pixel selections
  // (thumbnail gesture): Ctrl-presses call thumbnailSelectionLoad, and right-presses keep
  // the object selection for the thumbnail's own context menu.
  std::function<bool()> thumbnailSelectionActive;
  std::function<void(core::Uuid, Qt::KeyboardModifiers)> thumbnailSelectionLoad;
  // The object id when `point` (viewport) is on an object row's thumbnail.
  [[nodiscard]] std::optional<core::Uuid> thumbnailAt(QPoint point) const;
  // SWATCH-001: whether swatch drops on rows target Stroke (last active target).
  std::function<bool()> swatchStrokeActive;
  // Type-ahead would select rows behind the document selection, which follows only clicks;
  // focus follows the pointer into the tree, so stray tool keys would trigger it.
  void keyboardSearch(const QString& search) override;
  bool activateAudioFx(const QModelIndex&);
  bool activateAudioFxBadge(const QModelIndex&, QPoint);
  bool showAudioFxContextMenu(QPoint);
#include "hierarchy_tree_tags.inc"
#include "hierarchy_tree_graph_tags.inc"
#include "hierarchy_tree_tag_menu.inc"

protected:
  bool event(QEvent* event) override;
  bool viewportEvent(QEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

  void mousePressEvent(QMouseEvent *event) override;

  void mouseReleaseEvent(QMouseEvent *event) override;

  void mouseDoubleClickEvent(QMouseEvent *event) override;

  void startDrag(Qt::DropActions supported) override;
  [[nodiscard]] QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index,
                                                                     const QEvent* event = nullptr) const override;

  void dragEnterEvent(QDragEnterEvent *event) override;

  void dragMoveEvent(QDragMoveEvent *event) override;

  void dropEvent(QDropEvent *event) override;

private:
#include "hierarchy_tree_drag.inc"
#include "hierarchy_tree_drop.inc"
#include "hierarchy_tree_state_stroke.inc"
  bool swatchDragEvent(QDropEvent *event, bool drop);
  [[nodiscard]] std::optional<core::Uuid> appearanceOwnerAt(
      const QPoint &point) const;

  void acceptDrop(QDropEvent *event);

  void finishControlAction(const core::ActionResult &result);

  void reject(QDropEvent *event, QString message);
  // Selects the rows of the editor's selection, selected effect and point tag.
  void applySelection(bool reset, bool reveal);
  void selectAudioFxRows(QItemSelection&, QModelIndex&) const;
  bool audioFxDrag(QDropEvent*, bool drop);
  // Alt-dragging an artboard: between artboard rows it duplicates the artboard there
  // (no target), onto an artboard or among its objects it places an Artboard Instance.
  [[nodiscard]] std::optional<DropPreview> artboardPlacementPreview(const QPoint& point) const;
  [[nodiscard]] QModelIndexList effectRows(const core::EffectSelection& effect) const;
  void growColumn(const std::vector<QPersistentModelIndex>& rows);
  void publishTagState();

  core::EditorServices &editor_;
  HierarchyModel* model_{};
  FilterLayerReachBracket* reach_bracket_{};
  HierarchyFolding* folding_{};
  HierarchyFoldState* fold_state_{};
  core::EditorChangeTracker changes_;
  // Rows the current sync changed, for the column width.
  std::vector<QPersistentModelIndex> changed_rows_;
  bool syncing_rows_{};
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::optional<core::Uuid> dragged_artboard_;
  std::optional<core::Uuid> dragged_style_;
  std::optional<core::AudioFxSelection> dragged_audio_fx_;
  std::vector<core::Uuid> dragged_objects_;
  QString rename_candidate_id_;
  QString editing_name_id_;
  QElapsedTimer rename_click_timer_;
  bool consumed_tag_press_{};
  bool pending_blank_selection_{};
  // Pressing an unselected object row keeps the selection until release, so the row
  // can be dragged into a reference slot; a click selects on release.
  bool press_keeps_selection_{};
  // The object row pressed while the selection is kept; moving past the drag
  // distance drags it as a reference without selecting it.
  QPersistentModelIndex kept_press_row_;
  QPoint kept_press_position_;
  // The pressed mask chip's row and Mask; moving past the drag distance drags that Mask.
  QPersistentModelIndex chip_press_row_;
  core::Uuid chip_press_mask_;
  // Where any left press happened; selected rows start their drag from it.
  QPoint drag_press_position_;
  // The press came from a pen on Wayland: drags run in-app (InAppDrag).
  // A release delivered to the source after its own drag (Wayland) is not a click.
  bool drag_finished_{};
  QPoint tag_press_position_;
  QString pending_tag_id_;
  HierarchyTagFocus pending_tag_kind_{HierarchyTagFocus::none};
  // Collapsed tag stacks (style tag ids and node-row keys).
  QSet<QString> collapsed_tags_;
  QHash<QString, QString> last_active_styles_;
  QString focused_tag_owner_;
  HierarchyTagFocus focused_tag_{HierarchyTagFocus::none};
  std::optional<core::EffectSelection> last_tag_effect_;
  std::vector<core::EffectSelection> dragged_effects_;
  // dragged_effects_ came from the Appearance list, not from this tree's startDrag.
  bool appearance_effects_drag_{};
  std::optional<core::Uuid> last_tag_primary_;
  std::optional<core::Uuid> focused_style_;
  // focused_style_ was focused for a selected FX (its row or its reveal), not as a Style.
  bool effect_style_focus_{};
  std::uint64_t tag_selection_generation_{};
};

} // namespace vecto::ui::windows
