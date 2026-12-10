#include "attribute_help.hpp"
#include "blob_knife_tool_flyout.hpp"
#include "ui_icons.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {

BlobKnifeToolFlyout::BlobKnifeToolFlyout(std::function<void()> blob, std::function<void()> knife,
                                         std::function<void()> twirl, QWidget* parent)
  : FlyoutToolButton(parent) {
  setObjectName(QStringLiteral("BlobKnifeTool"));
  setToolButtonStyle(Qt::ToolButtonIconOnly);
  setPopupMode(QToolButton::DelayedPopup);
  menu_ = new QMenu(this);
  menu_->setObjectName(QStringLiteral("BlobKnifeToolFlyoutMenu"));
  menu_->setAccessibleName(QStringLiteral("Blob Brush, Knife and Twirl tools"));
  menu_->setStyleSheet(QStringLiteral("QMenu{icon-size:22px;}"));
  blob_ = menu_->addAction(ui_icon(u"rail/blob-brush", kFlyoutIconSize), QStringLiteral("Blob Brush"));
  blob_->setObjectName(QStringLiteral("BlobBrushTool"));
  blob_->setToolTip(QStringLiteral("Blob Brush (Shift+B) · paint filled shapes that merge with touching shapes of the same color · Ctrl erases"));
  blob_->setProperty("commandSearchShortcut", QStringLiteral("Shift+B"));
  knife_ = menu_->addAction(ui_icon(u"rail/knife", kFlyoutIconSize), QStringLiteral("Knife"));
  knife_->setObjectName(QStringLiteral("KnifeTool"));
  knife_->setToolTip(QStringLiteral("Knife (K) · select artwork, then draw a live cut · width 0 slices without a gap"));
  knife_->setProperty("commandSearchShortcut", QStringLiteral("K"));
  twirl_ = menu_->addAction(ui_icon(u"rail/twirl", kFlyoutIconSize), QStringLiteral("Twirl"));
  twirl_->setObjectName(QStringLiteral("TwirlTool"));
  twirl_->setToolTip(QStringLiteral("Twirl · hold over curves to twirl them around the brush · Ctrl reverses"));
  blob_->setCheckable(true);
  knife_->setCheckable(true);
  twirl_->setCheckable(true);
  connect(blob_, &QAction::triggered, this, [this, callback = std::move(blob)] { remember(blob_); callback(); });
  connect(knife_, &QAction::triggered, this, [this, callback = std::move(knife)] { remember(knife_); callback(); });
  connect(twirl_, &QAction::triggered, this, [this, callback = std::move(twirl)] { remember(twirl_); callback(); });
  connect(menu_, &QMenu::aboutToHide, this, [this] { catalogClosed(); });
  setCatalogPopup([this] { popupMenuBeside(menu_); });
  remember(blob_);
}

QMenu* BlobKnifeToolFlyout::popupMenu() const { return menu_; }

QAction* BlobKnifeToolFlyout::blobBrushAction() const { return blob_; }

QAction* BlobKnifeToolFlyout::knifeAction() const { return knife_; }

QAction* BlobKnifeToolFlyout::twirlAction() const { return twirl_; }

void BlobKnifeToolFlyout::setActiveTools(bool blob, bool knife, bool twirl) {
  // Canvas shortcuts can switch the tool without using the flyout.
  if (blob) remember(blob_);
  else if (knife) remember(knife_);
  else if (twirl) remember(twirl_);
  const QSignalBlocker blob_block(blob_), knife_block(knife_), twirl_block(twirl_);
  blob_->setChecked(blob);
  knife_->setChecked(knife);
  twirl_->setChecked(twirl);
  setChecked(blob || knife || twirl);
}

void BlobKnifeToolFlyout::remember(QAction* action) {
  if (defaultAction() == action) return;
  setDefaultAction(action);
  set_icon_button(this, action == blob_ ? u"rail/blob-brush" : action == knife_ ? u"rail/knife" : u"rail/twirl",
      action->toolTip() + QStringLiteral(" · hold or click the corner for Blob Brush, Knife and Twirl"),
      kToolRailIconSize, true);
  const auto shortcut = action->property("commandSearchShortcut").toString();
  bind_attribute_help(this, action->objectName(), {}, action->text() +
      (shortcut.isEmpty() ? QString{} : QStringLiteral(" · ") + shortcut));
}

}  // namespace vecto::ui::windows
