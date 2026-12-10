// Object Manager rows of constraint tags: selection, reordering and moving/copying
// between objects (docs/features/constraints.md section 5).
#include "hierarchy_tree.hpp"
#include "hierarchy_audio_fx.hpp"
#include "node_fx_controls.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/style_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QMimeData>
#include <QtCore/QTimer>
#include <QtGui/QDropEvent>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
bool constraint_row(const QModelIndex& row) {
  return row.isValid() && (row.data(Qt::UserRole + 1).toString() == QStringLiteral("constraint-tag") ||
      row.data(Qt::UserRole + 1).toString() == QStringLiteral("material-tag"));
}
core::Uuid row_id(const QModelIndex& row, int role = Qt::UserRole) {
  return core::Uuid{row.data(role).toString().toStdString()};
}
}  // namespace

bool HierarchyTree::activateConstraintTag(const QModelIndex& row, QPoint point, Qt::KeyboardModifiers modifiers) {
  if (!constraint_row(row)) return false;
  const auto tag = row_id(row);
  const auto& document = editor_.session.document();
  // A single click on a Material object or a Material tag switches an open Node Graph to the
  // Material's graph. A Material object's row then selects like any other object.
  const auto material = core::is_material(document, tag) ? std::optional{tag}
      : document.surface_materials.find_tag(tag) ? std::optional{document.surface_materials.find_tag(tag)->material}
      : std::nullopt;
  if (material && node_graph_show())
    if (const auto ref = material_graph_ref(document, *material)) node_graph_show()(*ref);
  if (material && *material == tag) return false;
  consumed_tag_press_ = true;
  rename_candidate_id_.clear();
  tag_press_position_ = point;
  auto tags = editor_.constraints.selected_tags();
  if (modifiers & (Qt::ControlModifier | Qt::ShiftModifier)) {
    if (const auto found = std::ranges::find(tags, tag); found != tags.end()) tags.erase(found);
    else tags.push_back(tag);
  } else if (std::ranges::find(tags, tag) == tags.end()) {
    tags = {tag};
  }
  pending_tag_id_ = row.data(Qt::UserRole).toString();
  pending_tag_kind_ = row.data(Qt::UserRole + 1).toString() == "material-tag"
      ? HierarchyTagFocus::none : HierarchyTagFocus::constraint;
  if (pending_tag_kind_ == HierarchyTagFocus::none) pending_tag_id_.clear();
  focusTag({}, HierarchyTagFocus::none);
  const auto result = editor_.constraints.select_tags(tags);
  if (result.ok) {
    setCurrentIndex(row);
    QTimer::singleShot(0, this, [this] { changed_(); });
  }
  setFocus(Qt::MouseFocusReason);
  return true;
}

void HierarchyTree::selectConstraintRows(QItemSelection& selection, QModelIndex& current) const {
  for (const auto& tag : editor_.constraints.selected_tags()) {
    const auto owner = editor_.constraints.tag_owner(tag);
    if (!owner) continue;
    const auto parent = model_->rowIndex(*owner);
    const auto id = QString::fromStdString(tag.text());
    for (int index = 0; index < model_->rowCount(parent); ++index) {
      const auto row = model_->index(index, 0, parent);
      if (constraint_row(row) && row.data(Qt::UserRole).toString() == id) {
        selection.select(row, row);
        if (!current.isValid()) current = row;
      }
    }
  }
}

bool HierarchyTree::toggleTagEnabled(const QModelIndex& row, QPoint point, Qt::KeyboardModifiers modifiers) {
  if (!hierarchy_tag_toggle(row)) return false;
  const int depth = row.data(kHierarchyDepthRole).toInt();
  const auto rect = visualRect(row);
  if (!QRect(hierarchy_control_x(kHierarchyEnableLeft, depth) - hierarchy_px(4), rect.top(), hierarchy_px(26), rect.height())
           .contains(point))
    return false;
  consumed_tag_press_ = true;
  rename_candidate_id_.clear();
  const bool enabled = hierarchy_tag_enabled(row);
  const auto kind = row.data(Qt::UserRole + 1).toString();
  const auto id = row_id(row);
  core::ActionResult result;
  if (constraint_row(row)) {
    const auto address = editor_.constraints.enabled_address(id);
    result = modifiers.testFlag(Qt::AltModifier)
        ? editor_.timeline.component_animation_command({address}, core::ComponentKeyCommand::set)
        : editor_.constraints.edit_properties({{address.property, !enabled}}, enabled ? "Disable Tag" : "Enable Tag");
  }
  else if (kind == QStringLiteral("appearance-effect"))
    result = editor_.effects.set_effect_enabled(row_id(row, Qt::UserRole + 2), id, !enabled);
  else if (kind == QStringLiteral("audio-fx-tag") || kind == QStringLiteral("audio-fx-effect")) {
    const core::AudioFxSelection clicked{row_id(row, Qt::UserRole + 2),
        kind == QStringLiteral("audio-fx-effect") ? id : core::Uuid{}, row_id(row, Qt::UserRole + 3)};
    auto refs = editor_.images.selected_audio_fx();
    if (std::ranges::find(refs, clicked) == refs.end()) refs = {clicked};
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& ref : refs)
      if (ref.effect.empty() == clicked.effect.empty())
        addresses.push_back(audio_fx_property(editor_.session.document(), ref, "enabled"));
    // Alt-click keys the current state, like the shared animation key gesture.
    result = modifiers.testFlag(Qt::AltModifier)
        ? editor_.timeline.component_animation_command(addresses, core::ComponentKeyCommand::set)
        : editor_.images.edit_audio_fx(addresses, !enabled);
  }
  else
    result = editor_.styles.set_style_tag_enabled(id, !enabled);
  finishControlAction(result);
  return true;
}

void HierarchyTree::dragKeptRow(const QModelIndex& row) {
  clearDropPreview();
  dragged_effects_.clear();
  dragged_artboard_.reset();
  dragged_style_.reset();
  dragged_objects_ = {row_id(row)};
  rename_candidate_id_.clear();
  executeCompactDrag({row}, model()->supportedDragActions());
  clearDropPreview();
  dragged_objects_.clear();
  drag_finished_ = true;
  applySelection(false, false);
}

void HierarchyTree::startDrag(Qt::DropActions supported) {
  clearDropPreview();
  dragged_effects_.clear();
  dragged_objects_.clear();
  dragged_audio_fx_.reset();
  QModelIndexList rows;
  for (const auto& row : selectedRowsInOrder()) {
    if (!row.flags().testFlag(Qt::ItemIsDragEnabled)) continue;
    rows.push_back(row);
    if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("appearance-effect"))
      dragged_effects_.push_back({row_id(row, Qt::UserRole + 2), row_id(row)});
  }
  dragged_artboard_.reset();
  dragged_style_.reset();
  if (const auto current = currentIndex(); current.isValid()) {
    const auto kind = current.data(Qt::UserRole + 1).toString();
    if (kind == QStringLiteral("artboard")) dragged_artboard_ = row_id(current);
    else if (kind == QStringLiteral("style-tag")) dragged_style_ = row_id(current);
    else if (kind == QStringLiteral("audio-fx-effect") || kind == QStringLiteral("audio-fx-tag")) {
      dragged_audio_fx_ = core::AudioFxSelection{row_id(current, Qt::UserRole + 2),
          kind == "audio-fx-effect" ? row_id(current) : core::Uuid{}, row_id(current, Qt::UserRole + 3)};
      rows = {current};
    }
  }
  // Drag payloads are independent of the owner's editing selection.
  const bool object_drag = !dragged_artboard_ && !dragged_style_ && !dragged_audio_fx_ && dragged_effects_.empty();
  if (object_drag) {
    for (const auto& row : rows) {
      const auto id = row_id(row);
      if (editor_.session.document().contains_node(id)) dragged_objects_.push_back(id);
    }
    if (dragged_objects_.empty()) return;
    rename_candidate_id_.clear();
  }
  executeCompactDrag(rows, supported);
  clearDropPreview();
  dragged_effects_.clear(); dragged_audio_fx_.reset();
  dragged_artboard_.reset(); dragged_style_.reset(); dragged_objects_.clear();
  drag_finished_ = true;
  if (object_drag) applySelection(false, false);
}

QItemSelectionModel::SelectionFlags HierarchyTree::selectionCommand(const QModelIndex& index, const QEvent* event) const {
  if (press_keeps_selection_ && event && event->type() == QEvent::MouseButtonPress) return QItemSelectionModel::NoUpdate;
  return QTreeView::selectionCommand(index, event);
}

bool HierarchyTree::constraintTagHover(const QDropEvent* event, const core::Uuid& tag) const {
  const auto& document = editor_.session.document();
  const auto source = document.object_constraints.owner_of_tag(tag);
  if (!source) return false;
  auto row = indexAt(event->position().toPoint());
  const bool alt = event->modifiers().testFlag(Qt::AltModifier);
  if (constraint_row(row) && !alt) return row_id(row, Qt::UserRole + 2) == *source;
  while (row.isValid() && !row.data(kHierarchyStyledRole).toBool()) row = row.parent();
  if (!row.isValid()) return false;
  const auto target = row_id(row);
  // Cheap feedback only; the command validates targets and locks.
  return (alt || target != *source) && core::valid_constraint_owner(document, target) &&
         !document.effective_lock(target, core::LockScope::full_branch) &&
         !document.effective_lock(target, core::LockScope::transform);
}

bool HierarchyTree::constraintTagDrop(QDropEvent* event, const core::Uuid& tag) {
  const auto& document = editor_.session.document();
  const auto source = document.object_constraints.owner_of_tag(tag);
  if (!source) { reject(event, QStringLiteral("The constraint no longer exists")); return true; }
  const bool alt = event->modifiers().testFlag(Qt::AltModifier);
  auto row = indexAt(event->position().toPoint());
  core::ActionResult result;
  if (constraint_row(row) && !alt && row_id(row, Qt::UserRole + 2) == *source) {
    // Dropping on another tag of the same object reorders the stack.
    const auto& tags = document.object_constraints.find(*source)->tags;
    const auto index = [&](const core::Uuid& id) {
      return static_cast<std::size_t>(std::ranges::find(tags, id, &core::ConstraintTag::id) - tags.begin());
    };
    auto before = index(row_id(row)) + (event->position().toPoint().y() > visualRect(row).center().y());
    if (index(tag) < before) --before;
    result = editor_.constraints.move_tag(tag, before);
  } else {
    while (row.isValid() && !row.data(kHierarchyStyledRole).toBool()) row = row.parent();
    if (!row.isValid()) { reject(event, QStringLiteral("Drop the constraint on an object")); return true; }
    result = editor_.constraints.transfer_tag(tag, row_id(row), alt);
  }
  if (!result.ok) reject(event, QString::fromStdString(result.message));
  else {
    event->setDropAction(alt ? Qt::CopyAction : Qt::MoveAction);
    event->accept();
    QTimer::singleShot(0, this, [this] { changed_(); });
  }
  return true;
}

}  // namespace vecto::ui::windows
#include "hierarchy_audio_fx.hpp"
