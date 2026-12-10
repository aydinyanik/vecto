#include "mask_drop_target.hpp"

#include "hierarchy_mask_rows.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QDropEvent>
#include <QtWidgets/QWidget>

#include <algorithm>

namespace vecto::ui::windows {

MaskDropTarget::MaskDropTarget(core::EditorServices& editor, QWidget* watched, Resolve resolve,
                               std::function<void()> changed, std::function<void(QString)> failed)
    : QObject(watched), editor_(editor), resolve_(std::move(resolve)), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  watched->setAcceptDrops(true);
  watched->installEventFilter(this);
}

bool MaskDropTarget::eventFilter(QObject* watched, QEvent* event) {
  const auto type = event->type();
  if (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::Drop) return QObject::eventFilter(watched, event);
  auto* drop = static_cast<QDropEvent*>(event);
  const auto mask = object_reference_from_mime(drop->mimeData());
  const auto& document = editor_.session.document();
  if (!mask || !document.masks.find(*mask)) return false;
  const auto entry = resolve_(drop->position().toPoint());
  if (!entry) { drop->ignore(); return true; }
  const auto modifiers = drop->modifiers();
  const bool alt = modifiers.testFlag(Qt::AltModifier);
  drop->setDropAction(alt ? Qt::CopyAction : Qt::MoveAction);
  if (type != QEvent::Drop) { drop->accept(); return true; }
  const auto* board = document.owning_artboard(entry->owner);
  const auto* children = document.children_of(entry->owner);
  if (!board || !children) { drop->ignore(); return true; }
  // The dropped Mask follows the entry's last Mask, so it combines last.
  const auto masks = component_masks(document, entry->owner, entry->entry);
  auto index = children->size();
  if (!masks.empty()) index = std::size_t(std::ranges::find(*children, masks.back()) - children->begin()) + 1;
  const auto mode = alt && modifiers.testFlag(Qt::ControlModifier) ? core::MaskPlacementMode::link
      : alt ? core::MaskPlacementMode::copy : core::MaskPlacementMode::move;
  const auto result = editor_.masks.place({*mask}, {board->id, entry->owner, index}, entry->entry, mode, true);
  if (!result.ok) { failed_(QString::fromStdString(result.message)); drop->ignore(); return true; }
  drop->accept();
  changed_();
  return true;
}

bool entry_masked(const core::Document& document, const core::Uuid& owner, const core::Uuid& entry) {
  return !component_masks(document, owner, entry).empty();
}

}  // namespace vecto::ui::windows
