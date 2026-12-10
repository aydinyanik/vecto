#include "hierarchy_folding.hpp"
#include "hierarchy_tree.hpp"
#include "hierarchy_navigation.hpp"
#include "hotkey_preferences.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtGui/QAction>

namespace vecto::ui::windows {
namespace {
constexpr const char* commands[]{"ObjectManagerFoldRows", "ObjectManagerUnfoldRows",
    "ObjectManagerFoldSelected", "ObjectManagerUnfoldSelected", "ObjectManagerFoldAll",
    "ObjectManagerUnfoldAll", "ObjectManagerToggleFold"};

}

HierarchyFolding::HierarchyFolding(HierarchyTree& tree, core::EditorServices& editor)
    : QObject(&tree), tree_(tree), editor_(editor) {
  tree_.installEventFilter(this);

}

QModelIndexList HierarchyFolding::roots(bool selected) const {
  QModelIndexList result;
  const auto& model = tree_.hierarchyModel();
  if (!selected) {
    for (int i = 0; i < model.rowCount(); ++i) result.push_back(model.index(i, 0));
  } else {
    for (const auto& id : editor_.session.selection().ordered) result.push_back(model.rowIndex(id));
    for (const auto& row : tree_.selectionModel()->selectedRows()) {
      const auto* key = model.rowKey(row);
      if (key && key->kind == HierarchyRowKind::artboard) result.push_back(row);
    }
  }
  return result;
}

void HierarchyFolding::invoke(const QString& id) {
  const auto rows = roots(!id.endsWith(QStringLiteral("All")));
  bool expanded = id.contains(QStringLiteral("Unfold"));
  if (id == QStringLiteral("ObjectManagerToggleFold"))
    expanded = std::ranges::any_of(rows, [this](const QModelIndex& row) {
      return row.isValid() && tree_.model()->hasChildren(row) && !tree_.isExpanded(row);
    });
  if (id.endsWith(QStringLiteral("Selected")) || id.endsWith(QStringLiteral("All")))
    set_hierarchies_expanded(tree_, rows, expanded);
  else for (const auto& row : rows) if (row.isValid()) tree_.setExpanded(row, expanded);
}

void HierarchyFolding::addActions(QMenu& menu) {
  menu.setToolTipsVisible(true);
  for (const auto* name : commands) {
    const auto id = QString::fromLatin1(name);
    const auto entry = hotkeys().commands().value(id);
    auto* action = menu.addAction(entry.title);
    action->setObjectName(id);
    action->setProperty("hotkeyId", id);
    action->setProperty("hotkeyBound", true);
    connect(action, &QAction::triggered, this, [this, id] { invoke(id); });
    hotkeys().observe(action, [action, id, entry] {
      const auto shortcut = hotkeys().binding(id).text();
      action->setText(entry.title + '\t' + shortcut);
      action->setToolTip(attribute_tooltip(id) + QStringLiteral(" · ") + shortcut);
      action->setProperty("commandSearchShortcut", shortcut);
    });
    connect(&menu, &QMenu::aboutToShow, action, [this, action, id] {
      action->setEnabled(id.endsWith(QStringLiteral("All")) || !roots(true).empty());
    });
  }
}

bool HierarchyFolding::eventFilter(QObject*, QEvent* event) {
  if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
    const auto* focus = QApplication::focusWidget();
    if ((focus != &tree_ && focus != tree_.viewport()) || QApplication::activePopupWidget() ||
        QApplication::activeModalWidget() || editor_.session.text_edit()) return false;
    const auto& key = *static_cast<QKeyEvent*>(event);
    for (const auto* name : commands) {
      const auto id = QString::fromLatin1(name);
      if (!hotkeys().matches(id, key)) continue;
      if (event->type() == QEvent::KeyPress && !key.isAutoRepeat()) invoke(id);
      event->accept(); return true;
    }
  }
  return false;
}
}  // namespace vecto::ui::windows
