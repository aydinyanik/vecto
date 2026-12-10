#include "effect_menu_preview.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {

EffectMenuPreview effect_menu_preview(core::EditorServices& editor,
    std::function<core::ActionResult(core::EffectType)> begin, std::function<void()> repaint) {
  return [&editor, begin = std::move(begin), repaint = std::move(repaint),
          token = std::make_shared<std::uint64_t>(0)](std::optional<core::EffectType> type) {
    if (*token) { editor.effects.end_effect_compare(*token); *token = 0; repaint(); }
    if (type && begin(*type).ok) { *token = editor.effects.effect_compare_token(); repaint(); }
  };
}

MenuHoverPreview::MenuHoverPreview(QMenu* root, std::function<void(QAction*)> preview)
  : QObject(root), root_(root), preview_(std::move(preview)) {
  auto menus = root->findChildren<QMenu*>(); menus.prepend(root);
  for (auto* menu : menus) {
    menu->installEventFilter(this);
    connect(menu, &QMenu::hovered, this, [this](QAction* action) { hover(action); });
    connect(menu, &QMenu::aboutToHide, this, [this, menu] {
      if (menu == root_) {
        clear();
        return;
      }
      // A closing submenu ends only a preview of its own rows. Qt hides a submenu after
      // the cursor has already selected a row in the parent menu; clearing that row's
      // preview here would cancel it and restart it on the next hovered signal.
      QAction* shown = apply_scheduled_ ? pending_.data() : current_.data();
      if (shown && menu->actions().contains(shown)) hover(nullptr);
    });
    connect(menu, &QMenu::triggered, this, [this] { clear(); });
  }
}

bool MenuHoverPreview::eventFilter(QObject* watched, QEvent* event) {
  auto* menu = qobject_cast<QMenu*>(watched);
  if (menu && event->type() == QEvent::MouseMove) {
    // The topmost open submenu receives every move, even outside its frame, and forwards
    // those to the parent menu under the cursor; only the menu that contains the cursor
    // may decide the hovered row. While a submenu is open, Qt keeps its row active as
    // the cursor travels toward it (sloppy submenu), so its hovered signal owns the
    // preview until Qt switches rows.
    const auto point = static_cast<QMouseEvent*>(event)->position().toPoint();
    const auto* active = menu->activeAction();
    const bool submenu_open = active && active->menu() && active->menu()->isVisible();
    if (menu->rect().contains(point) && !submenu_open)
      hover(menu->actionAt(point));
  }
  if (menu && event->type() == QEvent::Leave) {
    QTimer::singleShot(0, this, [this] {
      auto menus = root_->findChildren<QMenu*>(); menus.prepend(root_);
      for (const auto* candidate : menus)
        if (candidate->isVisible() && candidate->rect().contains(candidate->mapFromGlobal(vecto::ui::TabletInput::cursor_position()))) return;
      clear();
    });
  }
  return QObject::eventFilter(watched, event);
}

void MenuHoverPreview::hover(QAction* action) {
  if (action && (!action->isEnabled() || action->isSeparator() || action->menu())) action = nullptr;
  // While a submenu is open, one mouse move over a sibling row makes Qt reselect the
  // submenu's row and then select the sibling (QTBUG-20094 handling in
  // QMenuPrivate::setCurrentAction), emitting hovered for both. Applying each signal
  // would start and cancel the preview on every move, so only the last one counts.
  pending_ = action;
  if (apply_scheduled_) return;
  apply_scheduled_ = true;
  QTimer::singleShot(0, this, [this] {
    apply_scheduled_ = false;
    apply(pending_);
  });
}

void MenuHoverPreview::apply(QAction* action) {
  if (action == current_) return;
  current_ = action;
  preview_(action);
}

void MenuHoverPreview::clear() {
  pending_ = nullptr;
  apply(nullptr);
}

}  // namespace vecto::ui::windows
