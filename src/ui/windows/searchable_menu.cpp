#include "searchable_menu.hpp"

#include "command_usage.hpp"

#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtGui/QInputMethodEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>

#include <algorithm>
#include <functional>
#include <ranges>

namespace vecto::ui::windows {
namespace {

// Every row QMenu holds adds to its measuring and painting, so a long result list
// makes each keystroke slow.
constexpr int kMaxResults = 20;

class MenuSearch final : public QObject {
 public:
  MenuSearch(QMenu& menu, const QString& object_name, const QString& placeholder,
             const QString& accessible_name) : QObject(&menu), menu_(&menu) {
    search_ = new QLineEdit(menu_);
    search_->setObjectName(object_name);
    search_->setPlaceholderText(placeholder);
    search_->setAccessibleName(accessible_name);
    search_->setClearButtonEnabled(true);
    search_->setMinimumWidth(200);
    search_action_ = new QWidgetAction(menu_);
    search_action_->setDefaultWidget(search_);
    menu_->insertAction(menu_->actions().value(0), search_action_);
    status_separator_ = new QAction(menu_);
    status_separator_->setSeparator(true);
    status_ = new QAction(menu_);
    status_->setEnabled(false);
    search_->installEventFilter(this);
    menu_->installEventFilter(this);
    connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(menu_, &QMenu::aboutToShow, this, [this] {
      capture_actions();
      search_->clear();
      composing_ = false;
      QTimer::singleShot(0, this, [this] {
        if (menu_->isVisible()) search_->setFocus(Qt::PopupFocusReason);
      });
    });
  }

  QLineEdit* field() const { return search_; }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == search_ && event->type() == QEvent::InputMethod)
      composing_ = !static_cast<QInputMethodEvent*>(event)->preeditString().isEmpty();
    if (event->type() != QEvent::KeyPress || composing_) return false;
    const auto* key = static_cast<QKeyEvent*>(event);
    if (watched == search_) {
      if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        if (select_result(false)) QApplication::sendEvent(menu_, event);
        return true;
      }
      if (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up) {
        select_result(key->key() == Qt::Key_Up);
        return true;
      }
      if (key->key() == Qt::Key_Escape) {
        menu_->close();
        return true;
      }
    } else if (qobject_cast<QMenu*>(watched) && menu_->isVisible() &&
               !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
               (key->key() == Qt::Key_Backspace ||
                (!key->text().isEmpty() && key->text().front().isPrint()))) {
      // A hovered submenu owns the popup keyboard grab. Dismiss the nested
      // popups before editing so subsequent keystrokes reach the search too.
      for (const auto& submenu : submenus_ | std::views::reverse) {
        if (submenu && submenu->isVisible()) {
          submenu->hide();
        }
      }
      menu_->setActiveAction(search_action_);
      search_->setFocus(Qt::PopupFocusReason);
      QApplication::sendEvent(search_, event);
      return true;
    }
    return false;
  }

 private:
  struct Entry {
    QPointer<QAction> action;
    QString usage_key;
    QList<QPointer<QAction>> ancestors;
  };

  void collect(QMenu* menu, QSet<QAction*>& seen,
               const QList<QPointer<QAction>>& ancestors = {}) {
    if (menu != menu_) {
      menu->installEventFilter(this);
      submenus_.push_back(menu);
    }
    for (auto* action : menu->actions()) {
      if (action->isSeparator() || qobject_cast<QWidgetAction*>(action) || seen.contains(action))
        continue;
      seen.insert(action);
      if (auto* child = action->menu()) {
        auto parents = ancestors;
        parents.push_back(action);
        collect(child, seen, parents);
      } else {
        track_command_usage(*action);
        entries_.push_back({action, command_usage_key(*action), ancestors});
      }
    }
  }

  void capture_actions() {
    if (captured_) return;
    // Canvas commands are appended after the search field is installed.
    for (auto* action : menu_->actions())
      if (action != search_action_) original_actions_.push_back(action);
    QSet<QAction*> seen;
    collect(menu_, seen);
    captured_ = true;
  }

  void filter() {
    capture_actions();
    // QMenu resizes its popup after every changed action. On Wayland at a
    // fractional scale each resize changes the surface's viewport, so the old
    // buffer shows stretched until a new one arrives. Hold the size while the
    // rows change so that one keystroke resizes the popup once.
    const QSize minimum = menu_->minimumSize();
    const QSize maximum = menu_->maximumSize();
    menu_->setFixedSize(menu_->size());
    rebuild_rows();
    menu_->setMinimumSize(minimum);
    menu_->setMaximumSize(maximum);
    // The rows were measured against the held width. FontChange makes QMenu
    // measure them again and apply the final size.
    QEvent remeasure(QEvent::FontChange);
    QApplication::sendEvent(menu_, &remeasure);
  }

  void rebuild_rows() {
    // Change only this menu's membership, never shared action visibility or
    // enablement: the toolbar and Create menu keep their complete catalogs.
    menu_->setActiveAction(search_action_);
    for (auto* action : menu_->actions())
      if (action != search_action_) menu_->removeAction(action);
    const auto terms = search_->text().simplified().split(' ', Qt::SkipEmptyParts);
    if (terms.isEmpty()) {
      for (const auto& action : original_actions_)
        if (action) menu_->addAction(action);
      return;
    }
    QList<const Entry*> matches;
    for (const auto& entry : entries_) {
      if (!entry.action || !entry.action->isVisible()) continue;
      if (std::ranges::any_of(entry.ancestors, [](const auto& action) {
            return !action || !action->isEnabled() || !action->isVisible();
          })) continue;
      // Only the command's own name counts, not the submenus it sits in. Optional
      // keywords, such as a catalog name, match like the visible text.
      const auto name = entry.action->text().remove('&') + QLatin1Char(' ') +
          entry.action->property("vectoSearchText").toString();
      if (!std::ranges::all_of(terms, [&name](const QString& term) {
            return name.contains(term, Qt::CaseInsensitive);
          })) continue;
      matches.push_back(&entry);
    }
    // Rank before the cap so a much-used command cannot be cut off. Ties keep the
    // menu's own order.
    std::ranges::stable_sort(matches, std::greater<>{}, [](const Entry* entry) {
      return command_usage_count(entry->usage_key);
    });
    const int found = static_cast<int>(matches.size());
    for (const auto* entry : matches | std::views::take(kMaxResults))
      menu_->addAction(entry->action);
    if (found > 0) menu_->addAction(status_separator_);
    status_->setText(result_count_text(found));
    menu_->addAction(status_);
  }

  static QString result_count_text(int found) {
    if (found == 0) return QStringLiteral("No matches");
    if (found == 1) return QStringLiteral("1 result");
    if (found > kMaxResults) return QStringLiteral("%1 of %2 results").arg(kMaxResults).arg(found);
    return QStringLiteral("%1 results").arg(found);
  }

  bool select_result(bool last) {
    auto actions = menu_->actions();
    if (last) std::reverse(actions.begin(), actions.end());
    for (auto* action : actions) {
      if (action == search_action_ || action->isSeparator() ||
          qobject_cast<QWidgetAction*>(action) || !action->isVisible() || !action->isEnabled()) continue;
      menu_->setFocus(Qt::PopupFocusReason);
      menu_->setActiveAction(action);
      return true;
    }
    return false;
  }

  QMenu* menu_{};
  QLineEdit* search_{};
  QWidgetAction* search_action_{};
  QAction* status_separator_{};
  QAction* status_{};
  QList<QPointer<QAction>> original_actions_;
  QList<QPointer<QMenu>> submenus_;
  QList<Entry> entries_;
  bool captured_{};
  bool composing_{};
};

}  // namespace

QWidget* add_menu_search(QMenu& menu, const QString& object_name,
                         const QString& placeholder, const QString& accessible_name) {
  auto* search = new MenuSearch(menu, object_name, placeholder, accessible_name);
  return search->field();
}

}  // namespace vecto::ui::windows
