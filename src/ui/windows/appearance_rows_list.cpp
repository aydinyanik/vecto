#include "appearance_rows_list.hpp"
#include "hierarchy_tree_style.hpp"
#include "ui_icons.hpp"
#include "vecto/core/appearance.hpp"

#include <QtCore/QMimeData>

namespace vecto::ui::windows {

std::vector<core::EffectSelection> appearance_drag_effects(const QMimeData* mime) {
  std::vector<core::EffectSelection> effects;
  if (!mime) return effects;
  for (const auto& line : mime->data(QString::fromLatin1(kAppearanceRowsMime)).split('\n')) {
    const auto ids = line.split(' ');
    if (ids.size() != 2) continue;
    effects.push_back({core::Uuid{ids[0].toStdString()}, core::Uuid{ids[1].toStdString()}});
  }
  return effects;
}

AppearanceRowContextPopup::AppearanceRowContextPopup(QWidget* owner, QString role,
                          std::function<void(AppearanceRowCommand)> selected)
  : QFrame(owner), owner_(owner), selected_(std::move(selected)) {
  if (active_popup_) active_popup_->close();
  active_popup_ = this;
  setObjectName(QStringLiteral("AppearanceRowContextMenu"));
  setAttribute(Qt::WA_DeleteOnClose);
  if (owner_) owner_->installEventFilter(this);
  qApp->installEventFilter(this);
  setStyleSheet(QStringLiteral(
      "#AppearanceRowContextMenu{background:#20211E;border:1px solid #41433D;"
      "border-radius:6px;}"
      "#AppearanceRowContextMenu QPushButton{background:transparent;color:#E6E9E5;"
      "border:0;border-radius:3px;text-align:left;padding:5px 22px 5px 9px;}"
      "#AppearanceRowContextMenu QPushButton:hover{background:#3B3E39;color:#FFFFFF;}"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 4, 4, 4);
  layout->setSpacing(1);
  if (role == QStringLiteral("entry") || role == QStringLiteral("effect")) {
    addAction(layout, QStringLiteral("Copy"), AppearanceRowCommand::copy);
    addAction(layout, QStringLiteral("Paste"), AppearanceRowCommand::paste);
    addAction(layout, QStringLiteral("Duplicate"), AppearanceRowCommand::duplicate);
    addSeparator(layout);
    addAction(layout, QStringLiteral("Delete"), AppearanceRowCommand::remove);
  } else {
    addAction(layout, QStringLiteral("Make Unique"), AppearanceRowCommand::make_unique);
    addAction(layout, QStringLiteral("Delete Style"), AppearanceRowCommand::remove_style);
  }
}

AppearanceRowContextPopup::~AppearanceRowContextPopup() {
  if (active_popup_ == this) active_popup_.clear();
}

bool AppearanceRowContextPopup::eventFilter(QObject* watched, QEvent* event) {
  if (watched == owner_ && (event->type() == QEvent::Hide ||
                           event->type() == QEvent::Destroy)) close();
  if (event->type() == QEvent::MouseButtonPress) {
    if (auto* target = qobject_cast<QWidget*>(watched))
      if (target != this && !isAncestorOf(target)) close();
  } else if ((event->type() == QEvent::KeyPress &&
              static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) ||
             event->type() == QEvent::ApplicationDeactivate) {
    close();
  }
  return QFrame::eventFilter(watched, event);
}

void AppearanceRowContextPopup::addAction(QVBoxLayout* layout, const QString& text, AppearanceRowCommand command) {
  auto* button = new QPushButton(text, this);
  button->setMinimumWidth(118);
  connect(button, &QPushButton::clicked, this, [this, command] {
    if (selected_) selected_(command);
    close();
  });
  layout->addWidget(button);
}

void AppearanceRowContextPopup::addSeparator(QVBoxLayout* layout) {
  auto* line = new QFrame(this);
  line->setFixedHeight(1);
  line->setStyleSheet(QStringLiteral("background:#41433D;border:0;margin:2px 5px;"));
  layout->addWidget(line);
}

AppearanceRowsList::AppearanceRowsList(QWidget* parent)
  : QListWidget(parent) {
  setItemDelegate(new HierarchyItemDelegate(this));
  setFrameShape(QFrame::NoFrame);
  setMouseTracking(true);
  setStyleSheet(QStringLiteral("QListWidget{background:transparent;border:0;outline:0;padding:0;}"));
  setDragEnabled(true);
  setAcceptDrops(true);
  setDropIndicatorShown(true);
  setDefaultDropAction(Qt::MoveAction);
  setDragDropMode(QAbstractItemView::InternalMove);
}

void AppearanceRowsList::setDropRequested(DropRequested callback) { drop_requested_ = std::move(callback); }

void AppearanceRowsList::addStyleDivider() {
  auto* row = new QListWidgetItem(this);
  row->setData(Qt::UserRole, QStringLiteral("divider"));
  row->setData(kHierarchyCompactRole, true);
  row->setFlags(Qt::NoItemFlags); row->setSizeHint(QSize(0, 9));
}

void AppearanceRowsList::setRowPresentation(QListWidgetItem* row, QString name,
    QString icon, int depth, bool enabled, QString detail) {
  row->setText(name);
  row->setData(kHierarchyCompactRole, true);
  row->setData(kHierarchyNameRole, std::move(name));
  row->setData(kHierarchyCompactIconRole, std::move(icon));
  row->setData(kHierarchyDepthRole, depth);
  row->setData(kHierarchyEnabledRole, enabled);
  row->setData(kHierarchyDetailRole, std::move(detail));
}

void AppearanceRowsList::syncRowControls() {
  // Annotate the flattened stack for the same branch-line painter as Object Manager.
  std::vector<bool> next_at_depth;
  for (int index = count() - 1; index >= 0; --index) {
    auto* row = item(index);
    if (row->data(Qt::UserRole).toString() == QStringLiteral("divider")) {
      next_at_depth.clear();
      continue;
    }
    const auto depth = static_cast<std::size_t>(row->data(kHierarchyDepthRole).toInt());
    next_at_depth.resize(depth + 1, false);
    row->setData(kHierarchyHasNextSiblingRole, static_cast<bool>(next_at_depth[depth]));
    next_at_depth[depth] = true;
  }
  QByteArray ancestors;
  for (int index = 0; index < count(); ++index) {
    auto* row = item(index);
    const int depth = row->data(kHierarchyDepthRole).toInt();
    ancestors.resize(depth, '\0');
    row->setData(kHierarchyAncestorLinesRole, ancestors);
    ancestors.append(row->data(kHierarchyHasNextSiblingRole).toBool() ? '\1' : '\0');
    row->setData(kHierarchyCompactRole, true);
    if (!row->data(kHierarchyNameRole).isValid()) row->setData(kHierarchyNameRole, row->text());
    row->setData(kHierarchyHasChildrenRole, index + 1 < count() &&
        item(index + 1)->data(kHierarchyDepthRole).toInt() > depth);
    row->setData(kHierarchyExpandedRole, true);
  }
  // Reuse controls across refreshes, including refreshes during button activation.
  std::size_t used{};
  std::size_t buttons_used{};
  for (int index = 0; index < count(); ++index) {
    auto* row = item(index);
    // Hidden rows have no place to show a button; a graph row's settings show when it is selected.
    if (row->data(Qt::UserRole).toString() == QStringLiteral("effect") && !row->isHidden() &&
        !row->data(kAppearanceGraphRowRole).toBool()) {
      if (buttons_used == inspect_buttons_.size()) {
        auto* button = new QToolButton(viewport());
        button->setObjectName(QStringLiteral("AppearanceJumpToFx"));
        set_icon_button(button, u"arrow-right", QStringLiteral("Jump to FX"), QSize(14, 14));
        button->setText(QStringLiteral("Jump to FX"));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setStyleSheet(QStringLiteral("QToolButton{min-height:0;padding:2px 6px;}"));
        connect(button, &QToolButton::clicked, this, [this, button] {
          const auto id = button->property("appearanceEffectId").toString();
          const auto tag = button->property("appearanceStyleId").toString();
          for (int i = 0; i < count(); ++i) {
            auto* target = item(i);
            if (target->data(Qt::UserRole).toString() == QStringLiteral("effect") &&
                target->data(Qt::UserRole + 3).toString() == id &&
                target->data(Qt::UserRole + 5).toString() == tag) {
              if (inspectRequested) inspectRequested(target);
              return;
            }
          }
        });
        inspect_buttons_.push_back(button);
      }
      auto* button = inspect_buttons_[buttons_used++];
      button->setProperty("appearanceEffectId", row->data(Qt::UserRole + 3));
      button->setProperty("appearanceStyleId", row->data(Qt::UserRole + 5));
      const auto description = QStringLiteral("Jump to %1 FX settings").arg(row->text());
      button->setToolTip(description);
      button->setAccessibleName(description);
      const auto rect = visualItemRect(row);
      const int width = button->sizeHint().width();
      button->setGeometry(std::max(0, viewport()->width() - width - 6), rect.top() + 3,
                          width, kHierarchyRowHeight - 6);
      row->setData(kHierarchyTrailingSpaceRole, width + 6);
      button->show();
    }
    if (row->data(Qt::UserRole).toString() != QStringLiteral("divider")) continue;
    if (used == style_dividers_.size())
      style_dividers_.push_back(new AttributeSectionDivider(viewport()));
    auto* divider = style_dividers_[used++];
    divider->setGeometry(0, visualItemRect(row).center().y() - 1, viewport()->width(), 2);
    divider->show();
  }
  while (style_dividers_.size() > used) {
    delete style_dividers_.back();
    style_dividers_.pop_back();
  }
  while (inspect_buttons_.size() > buttons_used) {
    inspect_buttons_.back()->hide();
    inspect_buttons_.back()->deleteLater();
    inspect_buttons_.pop_back();
  }
}

void AppearanceRowsList::showContextMenu(const QPoint& position,
                     std::function<void(AppearanceRowCommand)> selected) {
  auto* row = itemAt(position);
  if (!row) return;
  setContextRow(row);
  const QString role = row->data(Qt::UserRole).toString();
  if (role != QStringLiteral("entry") && role != QStringLiteral("effect") &&
      role != QStringLiteral("tag")) return;
  if (row->data(kAppearanceGraphRowRole).toBool()) return;
  const QPoint global_position = viewport()->mapToGlobal(position);
  QPointer<QWidget> owner;
  for (QWidget* candidate = parentWidget(); candidate; candidate = candidate->parentWidget()) {
    if (candidate->objectName() == QStringLiteral("AppearanceSettingsPopover")) {
      owner = candidate;
      break;
    }
  }
  if (!owner) owner = window();
  QTimer::singleShot(0, this, [role, global_position, owner,
                               selected = std::move(selected)]() mutable {
    if (!owner) return;
    auto* menu = new AppearanceRowContextPopup(owner, role, std::move(selected));
    menu->adjustSize();
    const QPoint local = owner->mapFromGlobal(global_position);
    menu->move(std::clamp(local.x(), 4, std::max(4, owner->width() - menu->width() - 4)),
               std::clamp(local.y(), 4, std::max(4, owner->height() - menu->height() - 4)));
    menu->show();
    menu->raise();
  });
}

void AppearanceRowsList::resizeEvent(QResizeEvent* event) {
  QListWidget::resizeEvent(event);
  syncRowControls();
}

void AppearanceRowsList::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::RightButton && itemAt(event->position().toPoint())) {
    setContextRow(itemAt(event->position().toPoint()));
    event->accept();
    emit customContextMenuRequested(event->position().toPoint());
    return;
  }
  QListWidget::mousePressEvent(event);
}

void AppearanceRowsList::setContextRow(QListWidgetItem* row) {
  setCurrentItem(row, row->isSelected() ? QItemSelectionModel::NoUpdate
                                        : QItemSelectionModel::ClearAndSelect);
}

QMimeData* AppearanceRowsList::mimeData(const QList<QListWidgetItem*>& items) const {
  auto* mime = QListWidget::mimeData(items);
  if (!mime) return nullptr;
  QByteArray effects;
  for (const auto* row : items) {
    if (row->data(Qt::UserRole).toString() != QStringLiteral("effect")) {
      effects.clear();
      break;
    }
    effects += row->data(Qt::UserRole + 1).toString().toUtf8() + ' ' +
        row->data(Qt::UserRole + 3).toString().toUtf8() + '\n';
  }
  mime->setData(QString::fromLatin1(kAppearanceRowsMime), effects);
  return mime;
}

void AppearanceRowsList::dropEvent(QDropEvent* event) {
  auto* source = currentItem();
  auto* target = itemAt(event->position().toPoint());
  bool after{};
  if (target) {
    const auto indicator = dropIndicatorPosition();
    after = indicator == QAbstractItemView::BelowItem ||
        (indicator == QAbstractItemView::OnItem &&
         event->position().y() >= visualItemRect(target).center().y());
  } else {
    after = true;
  }
  if (!source || !drop_requested_) return event->ignore();
  const QString role = source->data(Qt::UserRole).toString();
  if (role == QStringLiteral("effect") && effectsDropRequested) {
    const bool inside = target && target->data(Qt::UserRole + 7).toBool() &&
        dropIndicatorPosition() == QAbstractItemView::OnItem;
    const bool copy = event->modifiers().testFlag(Qt::AltModifier);
    if (copy && event->modifiers().testFlag(Qt::ControlModifier)) return event->ignore();
    if (!effectsDropRequested(target, after, inside, copy)) return event->ignore();
    event->setDropAction(copy ? Qt::CopyAction : Qt::MoveAction);
    event->accept();
    return;
  }
  if (role != QStringLiteral("entry") && role != QStringLiteral("effect"))
    return event->ignore();
  const auto same_scope = [source, &role](const QListWidgetItem* item) {
    return item && item->data(Qt::UserRole).toString() == role &&
        item->data(Qt::UserRole + 1) == source->data(Qt::UserRole + 1) &&
        (role != QStringLiteral("entry") ||
         item->data(Qt::UserRole + 2) == source->data(Qt::UserRole + 2));
  };
  if (target && !same_scope(target)) return event->ignore();
  // Stack positions, not row counts: a part-scoped list (Bezier Handles) shows only some entries.
  std::size_t count{};
  for (int index = 0; index < this->count(); ++index)
    if (same_scope(item(index)))
      count = std::max<std::size_t>(count, item(index)->data(Qt::UserRole + 4).toULongLong() + 1U);
  if (count == 0) return event->ignore();
  const std::size_t old_index = source->data(Qt::UserRole + 4).toULongLong();
  const std::size_t boundary = target
      ? static_cast<std::size_t>(target->data(Qt::UserRole + 4).toULongLong()) +
            (after ? 1U : 0U)
      : count;
  const std::size_t destination = std::min(
      boundary - static_cast<std::size_t>(old_index < boundary), count - 1U);
  if (destination == old_index || !drop_requested_(source, destination))
    return event->ignore();
  event->setDropAction(Qt::MoveAction);
  event->accept();
}

}  // namespace vecto::ui::windows
