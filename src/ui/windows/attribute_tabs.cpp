#include "attribute_tabs.hpp"

#include <QtWidgets/QTabBar>

namespace vecto::ui::windows {
namespace {

// Icon-only tabs stay compact; text tabs size to their label.
class AttributeTabBar final : public QTabBar {
 public:
  using QTabBar::QTabBar;

 protected:
  QSize tabSizeHint(int index) const override {
    auto size = QTabBar::tabSizeHint(index);
    if (tabText(index).isEmpty() && !tabIcon(index).isNull()) size.setWidth(32);
    return size;
  }
  QSize minimumTabSizeHint(int index) const override { return tabSizeHint(index); }
};

}  // namespace

AttributeTabs::AttributeTabs(QWidget* parent) : QTabWidget(parent) {
  setTabBar(new AttributeTabBar(this));
  // The interface theme styles the Inspector's subtabs by these names.
  setObjectName(QStringLiteral("AttributeTabs"));
  tabBar()->setObjectName(QStringLiteral("AttributeTabBar"));
  tabBar()->setDrawBase(false);
}

}  // namespace vecto::ui::windows
