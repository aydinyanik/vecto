#include "hierarchy_tree.hpp"

#include "hierarchy_mask_chips.hpp"
#include "hierarchy_mask_rows.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QDropEvent>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

core::Uuid row_uuid(const QModelIndex& row, int role) { return core::Uuid{row.data(role).toString().toStdString()}; }

core::MaskPlacementMode placement_mode(Qt::KeyboardModifiers modifiers) {
  if (modifiers.testFlag(Qt::AltModifier) && modifiers.testFlag(Qt::ControlModifier)) return core::MaskPlacementMode::link;
  return modifiers.testFlag(Qt::AltModifier) ? core::MaskPlacementMode::copy : core::MaskPlacementMode::move;
}

}  // namespace

bool HierarchyTree::pressMaskChip(const QPersistentModelIndex& row, const QPoint& point) {
  const auto chips = row.data(kHierarchyMaskChipsRole).toList();
  if (chips.isEmpty()) return false;
  const auto mask = hierarchy_mask_chip_at(visualRect(row), chips, point);
  if (!mask) return false;
  consumed_tag_press_ = true;
  rename_candidate_id_.clear();
  // The Mask is selected on release, so dragging a chip keeps the current selection.
  chip_press_row_ = row;
  chip_press_mask_ = core::Uuid{mask->toStdString()};
  return true;
}

void HierarchyTree::dragMaskChip() {
  const auto row = std::exchange(chip_press_row_, QPersistentModelIndex{});
  if (!row.isValid() || !editor_.session.document().masks.find(chip_press_mask_)) return;
  clearDropPreview();
  dragged_effects_.clear();
  dragged_artboard_.reset();
  dragged_style_.reset();
  dragged_objects_ = {chip_press_mask_};
  executeCompactDrag({row}, model()->supportedDragActions());
  clearDropPreview();
  dragged_objects_.clear();
  drag_finished_ = true;
  applySelection(false, false);
}

bool HierarchyTree::draggingMasks() const {
  const auto& document = editor_.session.document();
  const auto& ids = dragged_objects_.empty() ? editor_.session.selection().ordered : dragged_objects_;
  return !ids.empty() && std::ranges::all_of(ids, [&](const core::Uuid& id) { return document.masks.find(id) != nullptr; });
}

auto HierarchyTree::maskComponentDrop(const QPoint& point) const -> std::optional<MaskDrop> {
  if (!draggingMasks()) return std::nullopt;
  const QPersistentModelIndex row = indexAt(point);
  const auto kind = row.data(Qt::UserRole + 1).toString();
  if (kind != QStringLiteral("appearance-effect") && kind != QStringLiteral("appearance-entry")) return std::nullopt;
  const auto& document = editor_.session.document();
  const auto owner = row_uuid(row, kHierarchyRowOwnerRole);
  const auto* board = document.owning_artboard(owner);
  const auto* children = document.children_of(owner);
  if (!board || !children) return std::nullopt;
  // A dropped Mask follows the component's last Mask, so it combines last.
  const auto component = row_uuid(row, Qt::UserRole);
  const auto masks = component_masks(document, owner, component);
  auto index = children->size();
  if (!masks.empty()) index = std::size_t(std::ranges::find(*children, masks.back()) - children->begin()) + 1;
  return MaskDrop{row, core::HierarchyTarget{board->id, owner, index}, component};
}

bool HierarchyTree::dropMasks(QDropEvent* event) {
  if (!draggingMasks()) return false;
  const auto ids = dragged_objects_.empty() ? editor_.session.selection().ordered : dragged_objects_;
  const auto mode = placement_mode(event->modifiers());
  core::ActionResult result;
  if (const auto drop = maskComponentDrop(event->position().toPoint())) {
    result = editor_.masks.place(ids, drop->target, drop->component, mode);
  } else if (const auto preview = objectDropPreview(event->position().toPoint()); preview && preview->target) {
    // Among objects a Mask masks its new parent's output.
    result = editor_.masks.place(ids, *preview->target, std::nullopt, mode);
  } else {
    return false;
  }
  if (!result.ok) {
    reject(event, QString::fromStdString(result.message));
    return true;
  }
  focusTagForRow({});
  acceptDrop(event);
  event->setDropAction(objectDropAction(event->modifiers()));
  return true;
}

}  // namespace vecto::ui::windows
