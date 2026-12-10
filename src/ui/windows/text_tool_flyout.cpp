#include "attribute_help.hpp"
#include "text_tool_flyout.hpp"

namespace vecto::ui::windows {

TextToolFlyout::TextToolFlyout(std::function<void()> text, std::function<void()> artistic,
               std::function<void()> fonts, QWidget* parent)
  : FlyoutToolButton(parent) {
  setObjectName(QStringLiteral("TextTool"));
  setToolButtonStyle(Qt::ToolButtonIconOnly);
  setPopupMode(QToolButton::DelayedPopup);
  menu_ = new QMenu(this);
  menu_->setObjectName(QStringLiteral("TextToolFlyoutMenu"));
  menu_->setAccessibleName(QStringLiteral("Text tools and Font Manager"));
  menu_->setStyleSheet(QStringLiteral("QMenu{icon-size:22px;}"));
  text_ = menu_->addAction(ui_icon(u"rail/text", kFlyoutIconSize), QStringLiteral("Text"));
  text_->setObjectName(QStringLiteral("TextTool"));
  text_->setToolTip(QStringLiteral("Text tool (T)"));
  text_->setProperty("commandSearchShortcut", QStringLiteral("T"));
  artistic_ = menu_->addAction(ui_icon(u"rail/text-on-curve", kFlyoutIconSize), QStringLiteral("Artistic Text on Curve"));
  artistic_->setObjectName(QStringLiteral("ArtisticTextTool"));
  artistic_->setToolTip(QStringLiteral("Artistic Text on Curve (Shift+T)"));
  artistic_->setProperty("commandSearchShortcut", QStringLiteral("Shift+T"));
  fonts_ = menu_->addAction(ui_icon(u"rail/font-manager", kFlyoutIconSize), QStringLiteral("Font Manager"));
  fonts_->setObjectName(QStringLiteral("OpenFontManagerMenuAction"));
  fonts_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
  text_->setCheckable(true);
  artistic_->setCheckable(true);
  connect(text_, &QAction::triggered, this, [this, callback = std::move(text)] {
    remember(text_); callback();
  });
  connect(artistic_, &QAction::triggered, this, [this, callback = std::move(artistic)] {
    remember(artistic_); callback();
  });
  connect(fonts_, &QAction::triggered, this, [callback = std::move(fonts)] { callback(); });
  connect(menu_, &QMenu::aboutToHide, this, [this] { catalogClosed(); });
  setCatalogPopup([this] { popupMenuBeside(menu_); });
  remember(text_);
}

QMenu* TextToolFlyout::popupMenu() const { return menu_; }

QAction* TextToolFlyout::textAction() const { return text_; }

QAction* TextToolFlyout::artisticAction() const { return artistic_; }

QAction* TextToolFlyout::fontManagerAction() const { return fonts_; }

void TextToolFlyout::setActiveTools(bool text, bool artistic) {
  // Canvas shortcuts can switch the tool without using the flyout.
  if (text) remember(text_);
  else if (artistic) remember(artistic_);
  const QSignalBlocker text_block(text_), artistic_block(artistic_);
  text_->setChecked(text);
  artistic_->setChecked(artistic);
  setChecked(text || artistic);
}

void TextToolFlyout::remember(QAction* action) {
  if (defaultAction() == action) return;
  setDefaultAction(action);
  set_icon_button(this, action == text_ ? u"rail/text" : u"rail/text-on-curve",
      action->toolTip() + QStringLiteral(" · hold or click the corner for text tools"),
      kToolRailIconSize, true);
  const auto shortcut = action->property("commandSearchShortcut").toString();
  bind_attribute_help(this, action->objectName(), {}, action->text() +
      (shortcut.isEmpty() ? QString{} : QStringLiteral(" · ") + shortcut));
}

}  // namespace vecto::ui::windows
