#include "creation_category_button.hpp"
#include "attribute_help.hpp"
#include "../tablet_input.hpp"
#include "searchable_menu.hpp"
#include "../system_cursor.hpp"

#include <QtGui/QAction>
#include <QtWidgets/QLineEdit>

namespace vecto::ui::windows {

CreationCategoryButton::CreationCategoryButton(QString text, QWidget* parent)
  : QPushButton(std::move(text), parent) {
  setObjectName(QStringLiteral("creationCategoryButton"));
  setProperty("hotkeyId", QStringLiteral("creationMenu:") + this->text());
  setCursor(system_cursor(Qt::PointingHandCursor));
  setAccessibleName(this->text() + QStringLiteral(" creation category"));
  connect(this, &QPushButton::clicked, this, [this] { popup(); });
}

void CreationCategoryButton::setPopupMenu(QMenu* menu) {
  if (menu_) {
    disconnect(menu_, &QMenu::aboutToHide, this, nullptr);
    disconnect(menu_->menuAction(), &QAction::changed, this, nullptr);
  }
  menu_ = menu;
  const auto sync_enabled = [this] { setEnabled(menu_ && menu_->menuAction()->isEnabled()); };
  if (menu_) connect(menu_->menuAction(), &QAction::changed, this, sync_enabled);
  sync_enabled();
  if (menu_ && !menu_->parent()) menu_->setParent(this);
  if (menu_ && !menu_->findChild<QLineEdit*>(QStringLiteral("creationMenuSearch"))) {
    auto* search = add_menu_search(*menu_, QStringLiteral("creationMenuSearch"),
        QStringLiteral("Search %1…").arg(text()),
        QStringLiteral("Search %1 creation menu").arg(text()));
    bind_attribute_help(search, QStringLiteral("creation.menu_search"));
  }
  if (menu_) connect(menu_, &QMenu::aboutToHide, this, [this] {
    // The popup grabs mouse events, so the button can miss its Leave event.
    // Wait for dismissal/replayed input before restoring the real hover state.
    QTimer::singleShot(0, this, [this] {
      if (menu_ && menu_->isVisible()) return;
      setDown(false);
      if (mouse_activation_ && hasFocus()) clearFocus();
      setAttribute(Qt::WA_UnderMouse, rect().contains(mapFromGlobal(vecto::ui::TabletInput::cursor_position())));
      update();
    });
  });
}

QMenu* CreationCategoryButton::popupMenu() const noexcept { return menu_; }

void CreationCategoryButton::setPopupDownward(bool downward) {
  if (downward_ == downward) return;
  downward_ = downward;
  update();
}

QSize CreationCategoryButton::sizeHint() const {
const int width = fontMetrics().horizontalAdvance(text()) + 32;
return {std::max(44, width), 32};
}

bool CreationCategoryButton::event(QEvent* event) {
  if (event->type() == QEvent::MouseButtonPress) mouse_activation_ = true;
  else if (event->type() == QEvent::KeyPress || event->type() == QEvent::Shortcut)
    mouse_activation_ = false;
  return QPushButton::event(event);
}

void CreationCategoryButton::paintEvent(QPaintEvent*) {
  QStylePainter painter(this);
  QStyleOptionButton option;
  initStyleOption(&option);
  option.text.clear();
  painter.drawControl(QStyle::CE_PushButton, option);

  const QColor foreground = isEnabled()
      ? palette().color(QPalette::ButtonText)
      : palette().color(QPalette::Disabled, QPalette::ButtonText);
  painter.setPen(foreground);
  QFont label_font = font();
  label_font.setWeight(QFont::DemiBold);
  painter.setFont(label_font);
  const QRect text_rect = rect().adjusted(8, 0, -24, 0);
  painter.drawText(text_rect, Qt::AlignLeft | Qt::AlignVCenter, text());

  const QSize icon_size{14, 14};
  const QPixmap chevron = ui_icon_pixmap(
      downward_ ? u"chevron-down" : u"chevron-up", icon_size, foreground.name(QColor::HexRgb).toLatin1(),
      devicePixelRatioF());
  const QPoint icon_top_left(width() - 8 - icon_size.width(),
                             (height() - icon_size.height()) / 2);
  painter.drawPixmap(icon_top_left, chevron);
}

void CreationCategoryButton::popup() {
  if (!isEnabled() || !menu_ || !menu_->menuAction()->isEnabled() || menu_->isEmpty()) return;
  if (auto* search = menu_->findChild<QLineEdit*>(QStringLiteral("creationMenuSearch")))
    search->clear();
  menu_->ensurePolished();
  const QSize popup_size = menu_->sizeHint().expandedTo(menu_->minimumSizeHint());
  const bool hotkey = property("hotkeyInvocation").toBool();
  if (hotkey) mouse_activation_ = false;
  QPoint popup = hotkey ? vecto::ui::TabletInput::cursor_position()
                       : mapToGlobal(QPoint(0, downward_ ? height() + 4 : -popup_size.height() - 4));
  if (const auto* screen = QApplication::screenAt(hotkey ? popup : mapToGlobal(rect().center()))) {
    const QRect available = screen->availableGeometry();
    popup.setX(std::clamp(popup.x(), available.left(),
                          std::max(available.left(), available.right() - popup_size.width() + 1)));
    popup.setY(std::clamp(popup.y(), available.top(),
                          std::max(available.top(), available.bottom() - popup_size.height() + 1)));
  }
  menu_->popup(popup);
}

}  // namespace vecto::ui::windows
