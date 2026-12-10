#include "hierarchy_tag_menu.hpp"
#include "hierarchy_tree.hpp"
#include "object_context_menu.hpp"
#include "object_manager_flow_preferences.hpp"
#include "filter_layer_reach_bracket.hpp"
#include "hierarchy_fold_state.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/style_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/object_capabilities.hpp"

#include <unordered_set>

namespace vecto::ui::windows {

Qt::DropAction HierarchyTree::objectDropAction(Qt::KeyboardModifiers modifiers) {
  return modifiers.testFlag(Qt::AltModifier) ? Qt::CopyAction : Qt::MoveAction;
}

auto HierarchyTree::objectDropPreview(const QPoint& point) const -> std::optional<DropPreview> {
  const auto& document = editor_.session.document();
  if (const auto mask = maskComponentDrop(point))
    return DropPreview{mask->row, mask->row, OnItem, mask->target, mask->row.data(kHierarchyDepthRole).toInt() + 1};
  const auto location = hierarchy_drop_location(*this, point, 1, [](const QModelIndex&) { return true; });
  if (!location) return std::nullopt;
  const QModelIndex row = location->anchor;
  if (!row.isValid()) {
    const auto scope = hierarchyModel().package_scope();
    const auto* board = scope ? document.owning_artboard(*scope) : document.find_artboard(editor_.session.active_artboard_id());
    const auto* children = scope ? document.children_of(*scope) : board ? &board->children : nullptr;
    if (!board || !children) return std::nullopt;
    return DropPreview{{}, {}, BelowItem,
        core::HierarchyTarget{board->id, scope, hierarchy_empty_drop_index(children->size())}, 1};
  }

  const auto position = location->position == HierarchyDropPosition::inside ? OnItem
      : location->position == HierarchyDropPosition::above ? AboveItem : BelowItem;
  const int depth = row.data(kHierarchyDepthRole).toInt();

  const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
  const bool artboard = row.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard");
  const auto* board = artboard ? document.find_artboard(id) : document.owning_artboard(id);
  if (!board) return std::nullopt;
  if (artboard || position == OnItem) {
    const auto* children = artboard ? &board->children : document.children_of(id);
    if (!children) return std::nullopt;
    return DropPreview{row, row, OnItem,
        core::HierarchyTarget{board->id, artboard ? std::nullopt : std::optional{id}, children->size()},
        depth + 1};
  }
  const auto parent = document.parent_of(id);
  const auto* siblings = parent ? document.children_of(*parent) : &board->children;
  if (!siblings) return std::nullopt;
  const auto found = std::ranges::find(*siblings, id);
  if (found == siblings->end()) return std::nullopt;
  const auto index = hierarchy_drop_index(static_cast<std::size_t>(found - siblings->begin()), position == AboveItem);
  return DropPreview{row, row.parent(), position,
      core::HierarchyTarget{board->id, parent, index}, depth};
}

auto HierarchyTree::artboardPlacementPreview(const QPoint& point) const -> std::optional<DropPreview> {
  if (!dragged_artboard_) return std::nullopt;
  // Between artboard rows (or past the last row) the drop duplicates the artboard there.
  const auto row = indexAt(point).siblingAtColumn(0);
  if (!row.isValid()) {
    const auto last = model()->index(model()->rowCount() - 1, 0);
    if (!last.isValid()) return std::nullopt;
    return DropPreview{last, {}, BelowItem, std::nullopt, 0};
  }
  if (!row.parent().isValid() && row.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard")) {
    const QRect rect = visualRect(row);
    const int margin = std::max(2, rect.height() / 4);
    if (point.y() < rect.top() + margin) return DropPreview{row, {}, AboveItem, std::nullopt, 0};
    if (point.y() > rect.bottom() - margin && !isExpanded(row)) return DropPreview{row, {}, BelowItem, std::nullopt, 0};
  }
  // Onto an artboard or among its objects, the drop places it as an Artboard Instance.
  auto preview = objectDropPreview(point);
  if (!preview || !preview->target) return std::nullopt;
  const auto& target = *preview->target;
  const auto& document = editor_.session.document();
  const auto* board = document.find_artboard(target.artboard);
  if (target.artboard == *dragged_artboard_ || !board || board->locks.contains(core::LockScope::hierarchy) ||
      (target.parent && document.effective_lock(*target.parent, core::LockScope::hierarchy, true)))
    return std::nullopt;
  return preview;
}

bool HierarchyTree::objectDropAllowed(const core::HierarchyTarget& target, Qt::KeyboardModifiers modifiers) const {
  const auto& document = editor_.session.document();
  const auto& ids = dragged_objects_.empty() ? editor_.session.selection().ordered : dragged_objects_;
  const auto* board = document.find_artboard(target.artboard);
  if (ids.empty() || !board || board->locks.contains(core::LockScope::hierarchy) ||
      (target.parent && document.effective_lock(*target.parent, core::LockScope::hierarchy, true))) return false;
  for (const auto& id : ids) {
    if (!document.node_kind(id)) return false;
    if (modifiers.testFlag(Qt::AltModifier)) continue;
    if (document.effective_lock(id, core::LockScope::hierarchy)) return false;
    for (auto parent = target.parent; parent; parent = document.parent_of(*parent))
      if (*parent == id) return false;
  }
  return true;
}

void HierarchyTree::refreshDropPreview() {
  if (!object_drop_position_) return;
  drop_preview_ = objectDropPreview(*object_drop_position_);
  if (drop_preview_ && !objectDropAllowed(*drop_preview_->target, object_drop_modifiers_))
    drop_preview_.reset();
  viewport()->update();
}

void HierarchyTree::clearDropPreview() {
  object_drop_position_.reset();
  if (drop_preview_) {
    drop_preview_.reset();
    viewport()->update();
  }
}

void HierarchyTree::dragLeaveEvent(QDragLeaveEvent* event) {
  clearDropPreview();
  if (appearance_effects_drag_) {
    dragged_effects_.clear();
    appearance_effects_drag_ = false;
  }
  QTreeView::dragLeaveEvent(event);
}

void HierarchyTree::dropHierarchyObjects(QDropEvent* event) {
  if (!event->mimeData()->hasFormat(QStringLiteral("application/x-qabstractitemmodeldatalist"))) {
    event->ignore();
    return;
  }
  const auto preview = objectDropPreview(event->position().toPoint());
  if (!preview || !objectDropAllowed(*preview->target, event->modifiers())) {
    reject(event, QStringLiteral("Choose an unlocked parent or a gap outside the dragged branch"));
    return;
  }
  if (dropMasks(event)) return;
  auto target = *preview->target;
  const auto ids = dragged_objects_.empty() ? editor_.session.selection().ordered : dragged_objects_;
  const auto modifiers = event->modifiers();
  target.preserve_artboard_coordinates=!(modifiers.testFlag(Qt::AltModifier) && modifiers.testFlag(Qt::ControlModifier));
  core::ActionResult result;
  if (modifiers.testFlag(Qt::AltModifier) && modifiers.testFlag(Qt::ControlModifier))
    result = editor_.hierarchy.create_linked_instances(ids, target);
  else if (modifiers.testFlag(Qt::AltModifier))
    result = editor_.hierarchy.duplicate_hierarchy(ids, target);
  else
    result = editor_.hierarchy.move_hierarchy(ids, target);
  if (!result.ok) {
    reject(event, QString::fromStdString(result.message));
    return;
  }
  focusTagForRow({});
  acceptDrop(event);
  event->setDropAction(objectDropAction(modifiers));
}

void HierarchyTree::paintEvent(QPaintEvent* event) {
  // Qt still computes before/inside/after for tag and artboard drags. Hide
  // only its native, full-width indicator while painting the orange preview.
  setDropIndicatorShown(false);
  QTreeView::paintEvent(event);
  setDropIndicatorShown(true);
  reach_bracket_->paint();
  if (!drop_preview_) return;
  const auto& preview = *drop_preview_;
  if (!preview.anchor.isValid()) return;
  paint_hierarchy_drop(*this, {preview.anchor, preview.parent,
      preview.position == OnItem ? HierarchyDropPosition::inside
          : preview.position == AboveItem ? HierarchyDropPosition::above : HierarchyDropPosition::below,
      0, preview.depth});
}

std::optional<core::NodeGraphRef> HierarchyTree::graphTagReference(const core::Uuid& tag) const {
  for (const auto& owner : core::graph_objects(editor_.session.document()))
    for (const auto& graph : editor_.session.document().object_of(owner)->node_graphs)
      if (graph.id == tag) return core::NodeGraphRef{owner, tag};
  return {};
}

bool HierarchyTree::nodeTagAt(const QModelIndex& row, QPoint point) const {
  return row.isValid() && !row.data(kHierarchyGraphsRole).toStringList().isEmpty() &&
      hierarchy_graph_rect(visualRect(row), row.data(kHierarchyHasPhysicsRole).toBool(),
          row.data(kHierarchyStyleTagsRole).toStringList().size()).contains(point);
}

std::optional<core::NodeGraphRef> HierarchyTree::nodeRowGraph(const QModelIndex& row) {
  if (!row.isValid() || row.data(Qt::UserRole + 1).toString() != QStringLiteral("node-graph")) return {};
  return core::NodeGraphRef{core::Uuid{row.data(Qt::UserRole + 2).toString().toStdString()}, core::Uuid{row.data(Qt::UserRole).toString().toStdString()}};
}

void HierarchyTree::toggleNodeRows(const QModelIndex& owner) {
  consumed_tag_press_ = true;
  rename_candidate_id_.clear();
  const QPersistentModelIndex row = owner;
  toggleStyle(owner, hierarchy_node_rows_key(owner.data(Qt::UserRole).toString()));
  const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
  if (editor_.session.selection().primary != id) (void)editor_.session.select(id, core::SelectionGesture::replace);
  setCurrentIndex(row);
  QTimer::singleShot(0, this, [this] { changed_(); });
}

// Dropping a graph row onto another row of the same object's stack reorders it.
bool HierarchyTree::nodeRowDrop(QDropEvent* event, const core::NodeGraphRef& graph) {
  const auto target = nodeRowGraph(indexAt(event->position().toPoint()));
  if (!target || target->owner != graph.owner || event->modifiers().testFlag(Qt::AltModifier)) return false;
  const auto* object = editor_.session.document().object_of(graph.owner);
  if (!object) return false;
  const auto index = [&](const core::Uuid& tag) {
    return static_cast<std::size_t>(std::ranges::find(object->node_graphs, tag, &core::NodeGraphTag::id) - object->node_graphs.begin());
  };
  const auto rect = visualRect(indexAt(event->position().toPoint()));
  auto before = index(target->tag) + (event->position().toPoint().y() > rect.center().y());
  const auto from = index(graph.tag);
  if (from < before) --before;
  const auto result = editor_.node_graphs.move_node_graph(graph, before);
  if (!result.ok) reject(event, QString::fromStdString(result.message));
  else {
    event->setDropAction(Qt::MoveAction); event->accept();
    QTimer::singleShot(0, this, [this] { changed_(); });
  }
  return true;
}

void HierarchyTree::activateGraphTag(const QModelIndex& row, core::NodeGraphRef graph, bool open) {
  consumed_tag_press_ = true;
  if (!open) { pending_tag_id_ = QString::fromStdString(graph.tag.text()); pending_tag_kind_ = HierarchyTagFocus::none; }
  focusTag(row, HierarchyTagFocus::none); focused_graph_ = graph;
  publishTagState();
  (void)editor_.point_tags.select_point_selection_tag(std::nullopt); (void)editor_.session.select_effect(std::nullopt);
  if (graphTagActivated) graphTagActivated(graph, open);
  else changed_();
}

void HierarchyTree::applySelection(bool reset, bool reveal) {
  QSignalBlocker blocker(this);
  QItemSelection selection;
  const auto select = [&](const QModelIndex& row) { if (row.isValid()) selection.select(row, row); };
  const auto selected = selectionModel()->selectedRows();
  // Artboard rows are session-only selection, separate from canonical object
  // IDs. Keep explicit Ctrl/Shift selections so Render Selected Artboards does
  // not collapse to the last activated board.
  if (!reset)
    for (const auto& row : selected)
      if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard")) select(row);
  const auto& objects = editor_.session.selection();
  // FX and constraint tags retain their owners as editing context, not as second selected rows.
  if (!editor_.session.selected_effect() && editor_.constraints.selected_tags().empty() && editor_.images.selected_audio_fx().empty())
    for (const auto& id : objects.ordered) select(model_->rowIndex(id));
  QModelIndex current;
  if (const auto& effect = editor_.session.selected_effect()) {
    // Keep a multi-effect selection that still includes the editor's effect.
    const auto effect_id = QString::fromStdString(effect->effect.text());
    QModelIndexList effects;
    bool kept = false;
    for (const auto& row : selected)
      if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("appearance-effect")) {
        effects.push_back(row);
        kept = kept || row.data(Qt::UserRole).toString() == effect_id;
      }
    const auto rows = effectRows(*effect);
    if (!kept) effects = rows;
    for (const auto& row : effects) select(row);
    for (const auto& row : rows) {
      auto owner = row.parent();
      while (owner.isValid() && !owner.data(kHierarchyStyledRole).toBool()) owner = owner.parent();
      if (!current.isValid() || (objects.primary && owner == model_->rowIndex(*objects.primary))) current = row;
    }
  }
  if (const auto& tag = editor_.point_tags.selected_point_selection_tag(); tag && editor_.point_tags.active_point_selection_tag()) {
    const auto owner = model_->rowIndex(tag->owner);
    const auto id = QString::fromStdString(tag->tag.text());
    for (int index = 0; index < model_->rowCount(owner); ++index) {
      const auto row = model_->index(index, 0, owner);
      if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("point-selection-tag") &&
          row.data(Qt::UserRole).toString() == id) { select(row); current = row; }
    }
  }
  selectConstraintRows(selection, current);
  selectAudioFxRows(selection, current);
  selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
  const auto primary = objects.primary ? model_->rowIndex(*objects.primary) : QModelIndex{};
  if (!current.isValid()) current = primary;
  if (current.isValid()) selectionModel()->setCurrentIndex(current, QItemSelectionModel::NoUpdate);
  blocker.unblock();
  if (!reveal) return;
  for (const auto& id : objects.ordered)
    for (auto parent = model_->rowIndex(id).parent(); parent.isValid() && !isExpanded(parent); parent = parent.parent())
      setExpanded(parent, true);
  if (primary.isValid() && current == primary) scrollTo(primary, QAbstractItemView::EnsureVisible);
}

QModelIndexList HierarchyTree::effectRows(const core::EffectSelection& effect) const {
  QModelIndexList rows;
  const auto id = QString::fromStdString(effect.effect.text());
  const auto find = [&](auto&& self, const QModelIndex& parent) -> void {
    for (int index = 0; index < model_->rowCount(parent); ++index) {
      const auto row = model_->index(index, 0, parent);
      const auto kind = row.data(Qt::UserRole + 1).toString();
      if (kind == QStringLiteral("appearance-effect") && row.data(Qt::UserRole).toString() == id) rows.push_back(row);
      if (kind == QStringLiteral("style-tag") || kind == QStringLiteral("appearance-effect")) self(self, row);
    }
  };
  // Only owners of a style linked to the effect's definition show its rows.
  std::unordered_set<core::Uuid> owners;
  for (const auto& tag : editor_.session.document().appearance.style_tags())
    if (tag.definition == effect.definition && owners.insert(tag.owner).second)
      find(find, model_->rowIndex(tag.owner));
  return rows;
}

void HierarchyTree::configureStateStrokes() {
  state_scroll_timer_.setInterval(40);
  connect(&state_scroll_timer_, &QTimer::timeout, this, [this] {
    if (!state_stroke_) return;
    const auto point = state_stroke_->last;
    const int direction = point.y() < 14 ? -1 :
        point.y() >= viewport()->height() - 14 ? 1 : 0;
    if (direction == 0 || point.x() < 0 || point.x() >= viewport()->width()) return;
    auto* bar = verticalScrollBar();
    const int step = verticalScrollMode() == QAbstractItemView::ScrollPerPixel
        ? kHierarchyRowHeight : 1;
    const int previous = bar->value();
    bar->setValue(previous + direction * step);
    if (bar->value() != previous) paintStateRows(point);
  });
}

bool HierarchyTree::beginStateStroke(const QModelIndex& item, QPoint point) {
  if (!item.data(kHierarchyStyledRole).toBool() ||
      item.data(Qt::UserRole+1).toString() == QStringLiteral("artboard")) return false;
  const auto row = visualRect(item);
  const int depth = item.data(kHierarchyDepthRole).toInt();
  const auto hit = [&](int left) {
    return QRect(hierarchy_control_x(left,depth)-hierarchy_px(4), row.top(),
        hierarchy_px(26), row.height()).contains(point);
  };
  std::optional<core::HierarchyStateControl> control;
  if (hit(kHierarchyEnableLeft) && item.data(kHierarchyEnabledAvailableRole).toBool())
    control = core::HierarchyStateControl::enabled;
  else if (hit(kHierarchyVisibilityLeft)) control = core::HierarchyStateControl::visibility;
  else if (item.data(kHierarchyLocksRole).toUInt() != 0 &&
           QRect(row.right()-hierarchy_px(33),row.top(),hierarchy_px(30),row.height()).contains(point))
    control = core::HierarchyStateControl::locks;
  if (!control) return false;
  const auto id = item.data(Qt::UserRole).toString();
  rename_candidate_id_.clear();
  rename_click_timer_.invalidate();
  setFocus(Qt::MouseFocusReason);
  const auto result = editor_.hierarchy.begin_hierarchy_state_stroke(core::Uuid{id.toStdString()}, *control);
  if (!result.ok) {
    consumed_tag_press_ = true;
    failed_(QString::fromStdString(result.message));
    return true;
  }
  state_stroke_ = StateStroke{*control,point,{id}};
  // The stroke owns this press; it is not a pending drag of the unselected row.
  kept_press_row_ = QPersistentModelIndex{};
  press_keeps_selection_ = false;
  const auto& selection = editor_.session.selection().ordered;
  if (*control != core::HierarchyStateControl::locks &&
      std::ranges::find(selection, core::Uuid{id.toStdString()}) != selection.end()) {
    std::vector<core::Uuid> targets;
    for (const auto& selected : selection) {
      if (!editor_.session.document().object_of(selected)) continue;
      targets.push_back(selected);
      state_stroke_->visited.insert(QString::fromStdString(selected.text()));
    }
    const auto batch = editor_.hierarchy.stream_hierarchy_state_stroke(targets);
    if (!batch.ok) {
      consumed_tag_press_ = true;
      finishStateStroke(false);
      failed_(QString::fromStdString(batch.message));
      return true;
    }
  }
  viewport()->grabMouse();
  state_scroll_timer_.start();
  changed_(); // The callback may sync the rows; retain only IDs and coordinates.
  return true;
}

void HierarchyTree::paintStateRows(QPoint point) {
  if (!state_stroke_) return;
  if (!editor_.hierarchy.hierarchy_state_stroke_active()) { finishStateStroke(false); return; }
  const QPoint previous = state_stroke_->last;
  state_stroke_->last = point;
  if (point.x() < 0 || point.x() >= viewport()->width() || viewport()->height() <= 0) return;
  const int top = std::clamp(std::min(previous.y(),point.y()),0,viewport()->height()-1);
  const int bottom = std::clamp(std::max(previous.y(),point.y()),0,viewport()->height()-1);
  std::vector<core::Uuid> ids;
  for (auto item = indexAt(QPoint(viewport()->width()/2,top)); item.isValid(); item = indexBelow(item)) {
    if (visualRect(item).top() > bottom) break;
    if (!item.data(kHierarchyStyledRole).toBool() ||
        item.data(Qt::UserRole+1).toString() == QStringLiteral("artboard")) continue;
    if (state_stroke_->control == core::HierarchyStateControl::enabled &&
        !item.data(kHierarchyEnabledAvailableRole).toBool()) continue;
    const auto id = item.data(Qt::UserRole).toString();
    if (state_stroke_->visited.contains(id)) continue;
    state_stroke_->visited.insert(id);
    ids.push_back(core::Uuid{id.toStdString()});
  }
  if (ids.empty()) return;
  const auto revision = editor_.session.document().mutation_revision();
  const auto result = editor_.hierarchy.stream_hierarchy_state_stroke(ids);
  if (!result.ok) {
    finishStateStroke(false);
    failed_(QString::fromStdString(result.message));
  } else if (editor_.session.document().mutation_revision() != revision) changed_();
}

void HierarchyTree::finishStateStroke(bool commit) {
  if (!state_stroke_) return;
  state_stroke_.reset();
  state_scroll_timer_.stop();
  if (QWidget::mouseGrabber() == viewport()) viewport()->releaseMouse();
  if (editor_.hierarchy.hierarchy_state_stroke_active()) {
    const auto result = commit ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
    if (!result.ok) failed_(QString::fromStdString(result.message));
  }
  changed_();
}

bool HierarchyTree::showTagContextMenu(QPoint point) {
  const QPersistentModelIndex row = indexAt(point);
  if (!row.isValid()) return false;
  if (const auto graph = nodeRowGraph(row)) {
    const auto global = viewport()->mapToGlobal(point); activateGraphTag(row.parent(), *graph, false);
    const auto* tag = core::node_graph(editor_.session.document(), *graph);
    if (!tag) return true;
    const bool enabled = tag->enabled;
    const bool linked = !tag->instance_tag.empty();
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("HierarchyNodeGraphMenu"));
    menu.addAction("Open Node Graph", [this, graph] { if (graphTagActivated) graphTagActivated(*graph, true); });
    menu.addAction(enabled ? "Disable" : "Enable", [this, graph, enabled] {
      finishControlAction(editor_.node_graphs.edit_graph_values({{graph->owner, core::graph_enabled_property(graph->tag)}}, !enabled));
    });
    if (linked) menu.addAction("Make Unique", [this, graph] { finishControlAction(editor_.node_graphs.make_node_graph_unique(*graph)); });
    menu.addAction("Instance on Selected Objects", [this, graph] {
      core::ActionResult result{false, "Select other objects to instance this graph onto"};
      for (const auto& owner : editor_.session.selection().ordered) if (owner != graph->owner) {
        result = editor_.node_graphs.instance_node_graph(*graph, owner);
        if (!result.ok) break;
      }
      finishControlAction(result);
    });
    menu.addSeparator();
    menu.addAction("Delete Node Graph", [this, graph] { finishControlAction(editor_.node_graphs.remove_node_graph(*graph)); });
    menu.exec(global); return true;
  }
  const auto kind = row.data(Qt::UserRole + 1).toString();
  const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
  const core::Uuid parent{row.data(Qt::UserRole + 2).toString().toStdString()};
  const bool has_physics = row.data(kHierarchyHasPhysicsRole).toBool();
  const auto rect = visualRect(row);
  const bool physics = has_physics && hierarchy_tag_rect(rect, true, true).contains(point);
  const bool fx = row.data(kHierarchyHasFxRole).toBool() &&
      hierarchy_tag_rect(rect, false, has_physics).contains(point);
  const bool component_tag = kind == "constraint-tag" || kind == "material-tag";
  const bool point_tag = kind == QStringLiteral("point-selection-tag");
  const bool style = kind == QStringLiteral("style-tag");
  const bool effect = kind == QStringLiteral("appearance-effect");
  if (!component_tag && !physics && !fx && !point_tag && !style && !effect) return false;

  // Copy identities before selection callbacks rebuild the tree.
  const QPoint global = viewport()->mapToGlobal(point);
  if (component_tag) activateConstraintTag(row, point, Qt::NoModifier);
  else if (physics || fx) {
    focusTag(row, physics ? HierarchyTagFocus::physics : HierarchyTagFocus::fx);
    (void)editor_.point_tags.select_point_selection_tag(std::nullopt);
    (void)editor_.session.select_effect(std::nullopt);
    if (std::ranges::find(editor_.session.selection().ordered, id) == editor_.session.selection().ordered.end())
      (void)editor_.session.select(id, core::SelectionGesture::replace);
    if (physics && physicsTagActivated) physicsTagActivated(id);
    else changed_();
  } else {
    // A row inside a multi-selection keeps the selection for the menu's action.
    if (selectionModel()->isSelected(row)) selectionModel()->setCurrentIndex(row, QItemSelectionModel::NoUpdate);
    else setCurrentIndex(row);
    emit clicked(row);
  }
  setFocus(Qt::MouseFocusReason);
  const auto selected_effects = selectedEffects();
  const core::EffectSelection clicked_effect{parent, id};
  const bool several_effects = effect && selected_effects.size() > 1 &&
      std::ranges::find(selected_effects, clicked_effect) != selected_effects.end();
  run_hierarchy_tag_menu(this, global, effect, several_effects ? static_cast<int>(selected_effects.size()) : 1, component_tag,
      [this, effect](QMenu& menu) { if (effect) add_mask_action(menu, editor_, changed_, failed_); },
      [this, id, parent, physics, fx, point_tag, style, component_tag, several_effects, selected_effects] {
    core::ActionResult result;
    if (several_effects) {
      result = editor_.effects.delete_effects(selected_effects);
      if (result.ok) focusTag({}, HierarchyTagFocus::none);
      finishControlAction(result);
      return;
    }
    if (component_tag) result = editor_.constraints.remove_tags(editor_.constraints.selected_tags());
    else if (point_tag) {
      result = editor_.point_tags.select_point_selection_tag(core::PointSelectionTagRef{parent, id});
      if (result.ok) result = editor_.point_tags.delete_point_selection_tag();
    } else if (style) result = editor_.styles.delete_style_tag(id);
    else if (physics || fx) result = editor_.physics.delete_owner_tags(id, physics);
    else result = editor_.effects.delete_effect(parent, id);
    if (result.ok) focusTag({}, HierarchyTagFocus::none);
    finishControlAction(result);
  });
  return true;
}

void HierarchyTree::focusTag(const QModelIndex& owner, HierarchyTagFocus tag) {
  focused_graph_.reset();
  focused_tag_owner_ = owner.isValid() ? owner.data(Qt::UserRole).toString() : QString{};
  focused_tag_ = tag;
  focused_style_.reset();
  effect_style_focus_ = false;
  publishTagState();
  viewport()->update();
}

void HierarchyTree::publishTagState() {
  fold_state_->saveTags(collapsed_tags_);
  HierarchyTagState state;
  state.owner = focused_tag_owner_;
  state.tag = focused_tag_;
  if (focused_style_) state.style = QString::fromStdString(focused_style_->text());
  if (focused_graph_) {
    state.graph_owner = QString::fromStdString(focused_graph_->owner.text());
    state.graph = QString::fromStdString(focused_graph_->tag.text());
  }
  state.collapsed = collapsed_tags_;
  model_->setTagState(std::move(state));
}

std::optional<core::Uuid> HierarchyTree::styleForRow(QModelIndex row) const {
  for (; row.isValid() && !row.data(kHierarchyStyledRole).toBool(); row = row.parent()) {
    const core::Uuid id{row.data(kHierarchyStyleIdRole).toString().toStdString()};
    if (editor_.session.document().appearance.find_style_tag(id)) return id;
  }
  return std::nullopt;
}

std::optional<core::Uuid> HierarchyTree::focusedStyle() const {
  const auto* tag = focused_style_ ? editor_.session.document().appearance.find_style_tag(*focused_style_) : nullptr;
  return tag && editor_.session.selection().primary == tag->owner ? focused_style_ : std::nullopt;
}

std::optional<core::Uuid> HierarchyTree::styleTagAt(const QModelIndex& owner, QPoint point) const {
  if (!owner.isValid()) return std::nullopt;
  const auto styles = owner.data(kHierarchyStyleTagsRole).toStringList();
  for (int i = 0; i < styles.size(); ++i)
    if (hierarchy_tag_rect(visualRect(owner), false,
        owner.data(kHierarchyHasPhysicsRole).toBool(), i, styles.size()).contains(point))
      return core::Uuid{styles[i].toStdString()};
  return std::nullopt;
}

void HierarchyTree::focusStyle(const QModelIndex& owner, const core::Uuid& style) {
  focusTag(owner, HierarchyTagFocus::fx);
  focused_style_ = style;
  last_active_styles_.insert(focused_tag_owner_, QString::fromStdString(style.text()));
  publishTagState();
}

void HierarchyTree::focusTagForRow(const QModelIndex& row) {
  auto owner = row;
  while (owner.isValid() && !owner.data(kHierarchyStyledRole).toBool()) owner = owner.parent();
  if (const auto style = styleForRow(row)) {
    focusStyle(owner, *style);
    effect_style_focus_ = row.data(Qt::UserRole + 1).toString() == QStringLiteral("appearance-effect");
  } else {
    focusTag(owner, HierarchyTagFocus::none);
  }
}

std::optional<core::Uuid> HierarchyTree::selectedEffectStyle(const core::Uuid& owner) const {
  const auto effect = editor_.session.selected_effect();
  if (!effect) return std::nullopt;
  const auto matches = [&](const core::Uuid& id) {
    const auto* tag = editor_.session.document().appearance.find_style_tag(id);
    return tag && tag->owner == owner && tag->definition == effect->definition;
  };
  if (focused_style_ && matches(*focused_style_)) return focused_style_;
  const core::Uuid active{last_active_styles_.value(QString::fromStdString(owner.text())).toStdString()};
  if (matches(active)) return active;
  if (const auto* appearance = editor_.session.document().appearance.appearance_of(owner))
    for (const auto& tag : appearance->style_tags) if (matches(tag)) return tag;
  return std::nullopt;
}

std::optional<core::Uuid> HierarchyTree::effectAddTarget() const {
  const auto owner = editor_.session.selection().primary;
  if (!owner) return std::nullopt;
  if (const auto row = currentIndex(); row.isValid() && selectionModel()->isSelected(row) &&
      row.data(Qt::UserRole + 1).toString() == QStringLiteral("style-tag")) {
    const auto* tag = editor_.session.document().appearance.find_style_tag(core::Uuid{row.data(Qt::UserRole).toString().toStdString()});
    if (tag && tag->owner == *owner) return tag->id;
  }
  if (const auto style = selectedEffectStyle(*owner)) return style;
  const auto valid = [&](const core::Uuid& id) {
    const auto* tag = editor_.session.document().appearance.find_style_tag(id);
    return tag && tag->owner == *owner;
  };
  if (focused_tag_ == HierarchyTagFocus::fx && focused_style_ && valid(*focused_style_)) return focused_style_;
  const core::Uuid active{last_active_styles_.value(QString::fromStdString(owner->text())).toStdString()};
  if (valid(active)) return active;
  // Document storage retains creation order independently of tag processing order.
  const auto& tags = editor_.session.document().appearance.style_tags();
  for (auto it = tags.rbegin(); it != tags.rend(); ++it) if (it->owner == *owner) return it->id;
  return std::nullopt;
}

void HierarchyTree::setStyleVisible(const QModelIndex& owner, const QString& style, bool visible) {
  if (visible) collapsed_tags_.remove(style);
  else collapsed_tags_.insert(style);
  for (int i = 0; i < model_->rowCount(owner); ++i) {
    const auto child = model_->index(i, 0, owner);
    if (child.data(kHierarchyStyleIdRole).toString() != style) continue;
    setRowHidden(i, owner, !visible);
    if (child.data(Qt::UserRole + 1).toString() == QStringLiteral("style-tag")) setExpanded(child, visible);
  }
}

void HierarchyTree::revealStyle(const QModelIndex& owner, const QString& style) {
  if (!owner.isValid()) return;
  setStyleVisible(owner, style, true);
  setExpanded(owner, true);
  publishTagState();
  viewport()->update();
}

void HierarchyTree::toggleStyle(const QModelIndex& owner, const QString& style) {
  if (!isExpanded(owner) || collapsed_tags_.contains(style)) {
    revealStyle(owner, style);
    return;
  }
  setStyleVisible(owner, style, false);
  publishTagState();
  viewport()->update();
}

void HierarchyTree::restoreTagState() {
  if (focused_graph_) {
    const auto* owner = editor_.session.document().object_of(focused_graph_->owner);
    if (!owner || editor_.session.selection().primary != focused_graph_->owner ||
        std::ranges::none_of(owner->node_graphs, [&](const auto& g) { return g.id == focused_graph_->tag; })) focused_graph_.reset();
  }
  for (auto it = last_active_styles_.begin(); it != last_active_styles_.end();) {
    const auto* tag = editor_.session.document().appearance.find_style_tag(core::Uuid{it.value().toStdString()});
    if (!tag || QString::fromStdString(tag->owner.text()) != it.key()) it = last_active_styles_.erase(it);
    else ++it;
  }
  for (auto it = collapsed_tags_.begin(); it != collapsed_tags_.end();) {
    const bool nodes = it->startsWith(QStringLiteral("nodes:"));
    if (nodes ? !editor_.session.document().object_of(core::Uuid{it->mid(6).toStdString()})
              : !editor_.session.document().appearance.find_style_tag(core::Uuid{it->toStdString()})) it = collapsed_tags_.erase(it);
    else ++it;
  }
  const bool primary_changed = last_tag_primary_ != editor_.session.selection().primary;
  if (focused_tag_ == HierarchyTagFocus::physics &&
      !editor_.session.document().physics.rope(core::Uuid{focused_tag_owner_.toStdString()}) &&
      !editor_.session.document().physics.fluid(core::Uuid{focused_tag_owner_.toStdString()}) &&
      !editor_.session.document().physics.rigid_body(core::Uuid{focused_tag_owner_.toStdString()})) {
    focused_tag_owner_.clear();
    focused_tag_ = HierarchyTagFocus::none;
  }
  if (primary_changed &&
      (!editor_.session.selection().primary ||
       QString::fromStdString(editor_.session.selection().primary->text()) != focused_tag_owner_)) {
    focused_tag_owner_.clear();
    focused_tag_ = HierarchyTagFocus::none;
    focused_style_.reset();
  }
  // A Style focused for its selected FX ends with that FX once the object is selected again
  // by any route (canvas, keyboard, commands). Otherwise the Attributes keep showing the
  // Style-only Appearance inspector for a plain object selection.
  const auto selection_generation = editor_.session.selection_intent_generation();
  if (effect_style_focus_ && !editor_.session.selected_effect() &&
      selection_generation != tag_selection_generation_) {
    focused_tag_owner_.clear();
    focused_tag_ = HierarchyTagFocus::none;
    focused_style_.reset();
    effect_style_focus_ = false;
  }
  tag_selection_generation_ = selection_generation;
  if (focused_style_ && !editor_.session.document().appearance.find_style_tag(*focused_style_)) focused_style_.reset();
  last_tag_primary_ = editor_.session.selection().primary;
  // Only a new effect selection reopens its stack. Editing a selected effect
  // must respect an explicit collapse made with the FX button.
  if (editor_.session.selected_effect() && (primary_changed || editor_.session.selected_effect() != last_tag_effect_)) {
    const auto preferred = editor_.session.selection().primary ? selectedEffectStyle(*editor_.session.selection().primary) : std::nullopt;
    for (const auto& row : effectRows(*editor_.session.selected_effect())) {
      auto owner = row.parent();
      while (owner.isValid() && !owner.data(kHierarchyStyledRole).toBool()) owner = owner.parent();
      const auto style = styleForRow(row);
      if (!owner.isValid() || !style || (preferred && style != preferred) ||
          (editor_.session.selection().primary && owner.data(Qt::UserRole).toString().toStdString() != editor_.session.selection().primary->text())) continue;
      const QPersistentModelIndex owner_row = owner;
      revealStyle(owner_row, QString::fromStdString(style->text()));
      focusStyle(owner_row, *style);
      effect_style_focus_ = true;
      for (auto parent = owner_row.parent(); parent.isValid(); parent = parent.parent()) setExpanded(parent, true);
      break;
    }
  }
  last_tag_effect_ = editor_.session.selected_effect();
  publishTagState();
}

bool HierarchyTree::deleteFocusedTag() {
  if (const auto refs = editor_.images.selected_audio_fx(); !refs.empty()) {
    const bool chains = std::ranges::any_of(refs, [](const auto& ref) { return ref.effect.empty(); });
    const auto result = chains ? editor_.images.remove_audio_chains(refs) : editor_.images.remove_audio_effects(refs);
    finishControlAction(result);
    return true;
  }
  if (const auto tags = editor_.constraints.selected_tags(); !tags.empty()) {
    finishControlAction(editor_.constraints.remove_tags(tags)); return true;
  }
  // Selected FX rows are what Delete acts on, whichever tag holds focus.
  if (const auto& effect = editor_.session.selected_effect()) {
    const auto effects = selectedEffects();
    if (std::ranges::find(effects, *effect) != effects.end()) {
      const auto result = editor_.effects.delete_effects(effects);
      if (result.ok) focusTag({}, HierarchyTagFocus::none);
      finishControlAction(result);
      return true;
    }
  }
  if (focused_graph_) {
    const auto result = editor_.node_graphs.remove_node_graph(*focused_graph_);
    if (result.ok) focused_graph_.reset(); finishControlAction(result); return true;
  }
  if (editor_.point_tags.active_point_selection_tag()) {
    finishControlAction(editor_.point_tags.delete_point_selection_tag());
    return true;
  }
  if (focused_tag_ == HierarchyTagFocus::none && !focused_style_) return false;
  const core::Uuid owner{focused_tag_owner_.toStdString()};
  core::ActionResult result;
  if (focused_tag_ == HierarchyTagFocus::fx && editor_.session.selected_effect()) {
    const auto effect = *editor_.session.selected_effect();
    result = editor_.effects.delete_effect(effect.definition, effect.effect);
  } else if (focused_style_) result = editor_.styles.delete_style_tag(*focused_style_);
  else if (focused_tag_ == HierarchyTagFocus::physics) result = editor_.physics.delete_owner_tags(owner, true);
  else return false;
  if (result.ok) focusTag({}, HierarchyTagFocus::none);
  finishControlAction(result);
  return true;
}

bool HierarchyTree::ownerTagMime(const QMimeData* mime) const {
  if (!mime || !mime->hasFormat(tag_mime)) return false;
  const auto payload = mime->data(tag_mime).split('\n');
  return payload.size() == 3 && payload[2] == QByteArray::fromStdString(editor_.session.document().id().text()) &&
      (payload[1] == "physics" || payload[1] == "style" || payload[1] == "graph" || payload[1] == "constraint");
}

Qt::DropAction HierarchyTree::ownerTagAction(Qt::KeyboardModifiers modifiers, bool) {
  if (!modifiers.testFlag(Qt::AltModifier)) return Qt::MoveAction;
  return modifiers.testFlag(Qt::ControlModifier) ? Qt::LinkAction : Qt::CopyAction;
}

std::size_t HierarchyTree::styleDropIndex(const QModelIndex& owner, QPoint point) const {
  const auto styles = owner.data(kHierarchyStyleTagsRole).toStringList();
  for (int i = 0; i < styles.size(); ++i) {
    const auto rect = hierarchy_tag_rect(visualRect(owner), false,
        owner.data(kHierarchyHasPhysicsRole).toBool(), i, styles.size());
    if (rect.contains(point)) return static_cast<std::size_t>(i + (point.x() > rect.center().x()));
  }
  return static_cast<std::size_t>(styles.size());
}

bool HierarchyTree::ownerTagHoverTarget(const QDropEvent* event) const {
  if (event->source() && event->source() != this) return false;
  const auto payload = event->mimeData()->data(tag_mime).split('\n');
  if (!ownerTagMime(event->mimeData())) return false;
  if (payload[1] == "constraint") return constraintTagHover(event, core::Uuid{payload[0].toStdString()});
  auto row = indexAt(event->position().toPoint());
  if (const auto target = payload[1] == "graph" ? nodeRowGraph(row) : std::nullopt;
      target && !event->modifiers().testFlag(Qt::AltModifier))
    return target->owner == graphTagReference(core::Uuid{payload[0].toStdString()}).value_or(core::NodeGraphRef{}).owner;
  while (row.isValid() && !row.data(kHierarchyStyledRole).toBool()) row = row.parent();
  if (!row.isValid()) return false;
  const core::Uuid id{payload[0].toStdString()};
  const core::Uuid target{row.data(Qt::UserRole).toString().toStdString()};
  const auto& document = editor_.session.document();
  const auto* style = payload[1] == "style" ? document.appearance.find_style_tag(id) : nullptr;
  if (payload[1] == "style" && !style) return false;
  const auto graph = payload[1] == "graph" ? graphTagReference(id) : std::nullopt;
  if (payload[1] == "graph" && !graph) return false;
  const auto source = graph ? graph->owner : style ? style->owner : id;
  const auto locked = [&](const core::Uuid& owner) {
    return document.effective_lock(owner, core::LockScope::full_branch) ||
        document.effective_lock(owner, core::LockScope::hierarchy) ||
        document.effective_lock(owner, core::LockScope::transform);
  };
  const auto action = ownerTagAction(event->modifiers(), graph.has_value());
  if ((!style && source == target && (!graph || action == Qt::MoveAction)) || locked(target) ||
      (action != Qt::CopyAction && locked(source))) return false;
  // Cheap feedback only. The Editor remains the final eligibility authority;
  // hovering must not clone a document or evaluate target geometry.
  if (payload[1] == "physics")
    return (document.physics.rigid_body(source) || document.physics.rope(source) || document.physics.fluid(source)) &&
        document.object_of(target) && !document.physics.rigid_body(target) && !document.physics.rope(target) && !document.physics.fluid(target) &&
        (!document.physics.fluid(source)||document.physics.fluid_owner_kind(target));
  if (graph) return document.object_of(target) != nullptr;
  if (!style) return false;
  if (document.appearance.appearance_of(target)) return true;
  // FX-only tags also land where Add FX can put FX, such as a plain Null.
  const auto* definition = document.appearance.find_style_definition(style->definition);
  return definition && definition->entries.empty() && !document.masks.find(target) &&
      core::object_capabilities(document, target).image_effects;
}

void HierarchyTree::beginTagDrag() {
  if (pending_tag_id_.isEmpty()) return;
  // Selection refresh or a thumbnail gesture must not redirect this drag.
  const QString id = std::exchange(pending_tag_id_, QString{});
  const auto kind = pending_tag_kind_;
  setAccessibleDescription(QStringLiteral("Dragging selected tag ") + id);
  auto* mime = new QMimeData;
  mime->setData(tag_mime, id.toUtf8() + '\n' +
      (kind == HierarchyTagFocus::physics ? "physics" : kind == HierarchyTagFocus::constraint ? "constraint"
       : kind == HierarchyTagFocus::none ? "graph" : "style") + '\n' +
      QByteArray::fromStdString(editor_.session.document().id().text()));
  QDrag drag(this); drag.setMimeData(mime);
  consumed_tag_press_ = false;
  const bool graph = kind == HierarchyTagFocus::none;
  drag.exec(Qt::MoveAction | Qt::CopyAction | Qt::LinkAction, ownerTagAction(QApplication::keyboardModifiers(), graph));
}

bool HierarchyTree::ownerTagDrop(QDropEvent* event) {
  if (!event->mimeData()->hasFormat(tag_mime)) return false;
  const auto payload = event->mimeData()->data(tag_mime).split('\n');
  if (payload.size() == 3 && payload[1] == "constraint" && (!event->source() || event->source() == this) && ownerTagMime(event->mimeData()))
    return constraintTagDrop(event, core::Uuid{payload[0].toStdString()});
  if (payload.size() == 3 && payload[1] == "graph" && (!event->source() || event->source() == this))
    if (const auto graph = graphTagReference(core::Uuid{payload[0].toStdString()}); graph && nodeRowDrop(event, *graph)) return true;
  auto row = indexAt(event->position().toPoint());
  while (row.isValid() && !row.data(kHierarchyStyledRole).toBool()) row = row.parent();
  if (!ownerTagMime(event->mimeData()) || (event->source() && event->source() != this) || !row.isValid()) {
    reject(event, QStringLiteral("Choose a compatible object in this document")); return true;
  }
  const bool alt = event->modifiers().testFlag(Qt::AltModifier);
  const bool linked = alt && event->modifiers().testFlag(Qt::ControlModifier);
  const core::Uuid source{payload[0].toStdString()};
  const core::Uuid target{row.data(Qt::UserRole).toString().toStdString()};
  const auto graph = payload[1] == "graph" ? graphTagReference(source) : std::nullopt;
  if (payload[1] == "graph" && !graph) { reject(event, QStringLiteral("The graph tag no longer exists")); return true; }
  const auto index = styleDropIndex(row, event->position().toPoint());
  const auto result = graph ? (linked ? editor_.node_graphs.instance_node_graph(*graph, target) : editor_.node_graphs.transfer_node_graph(*graph, target, alt))
      : payload[1] == "physics" ? editor_.physics.transfer_owner_tags(source, target, true, alt, linked)
      : linked ? editor_.styles.link_style_tag(source, target, index)
      : alt ? editor_.styles.copy_style_tag(source, target, index)
      : editor_.styles.move_style_tag(source, target, index);
  if (!result.ok) reject(event, QString::fromStdString(result.message));
  else {
    event->setDropAction(ownerTagAction(event->modifiers(), graph.has_value()));
    event->accept();
    focusTag({}, HierarchyTagFocus::none);
    QTimer::singleShot(0, this, [this] { changed_(); });
  }
  return true;
}

}  // namespace vecto::ui::windows
