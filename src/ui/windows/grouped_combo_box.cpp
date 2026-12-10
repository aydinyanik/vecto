#include "grouped_combo_box.hpp"
#include "attribute_help.hpp"
#include "searchable_menu.hpp"

#include <QtCore/QHash>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {

void GroupedComboBox::setMenuSearch(QString object_name, QString placeholder, QString accessible_name,
                                    QString help_id) {
  search_object_name_ = std::move(object_name);
  search_placeholder_ = std::move(placeholder);
  search_accessible_name_ = std::move(accessible_name);
  search_help_id_ = std::move(help_id);
}

void GroupedComboBox::showPopup() {
  const auto path=[this](int row){return itemData(row,group_role).toStringList();};
  QHash<QString,int> sizes;
  for(int row=0;row<count();++row) if(const auto p=path(row);!p.isEmpty()) ++sizes[p.join(QChar(0x1f))];
  if(sizes.isEmpty()) { QComboBox::showPopup(); return; }
  QMenu menu(this); menu.setObjectName(objectName()+QStringLiteral("Menu"));
  menu.setToolTipsVisible(true); menu.setMinimumWidth(width());
  QHash<QString,QMenu*> menus;
  bool separated=false;
  for(int row=0;row<count();++row) {
    auto p=path(row); auto text=itemData(row,menu_text_role).toString();
    if(!p.isEmpty() && sizes.value(p.join(QChar(0x1f)))==1) { p.removeLast(); text.clear(); }
    QMenu* target=&menu; QString key;
    for(const auto& name:p) {
      key+=name+QChar(0x1f);
      auto*& sub=menus[key];
      if(!sub) {
        if(target==&menu && !separated) { menu.addSeparator(); separated=true; }
        // Menu titles treat "&" as a mnemonic marker; show names such as "Postal & Shipping" literally.
        sub=target->addMenu(QString(name).replace(QLatin1Char('&'),QStringLiteral("&&"))); sub->setToolTipsVisible(true);
      }
      if(row==currentIndex()) { auto font=sub->menuAction()->font(); font.setBold(true); sub->menuAction()->setFont(font); }
      target=sub;
    }
    auto* action=target->addAction((text.isEmpty()?itemText(row):text).replace(QLatin1Char('&'),QStringLiteral("&&")));
    action->setCheckable(true); action->setChecked(row==currentIndex());
    action->setToolTip(itemData(row,Qt::ToolTipRole).toString());
    action->setProperty("vectoSearchText", itemData(row, search_text_role));
    QObject::connect(action,&QAction::triggered,this,[this,row]{
      setCurrentIndex(row); emit activated(row); emit textActivated(itemText(row));
    });
  }
  if(!search_object_name_.isEmpty()) {
    add_menu_search(menu, search_object_name_, search_placeholder_, search_accessible_name_);
    if(auto* search=menu.findChild<QLineEdit*>(search_object_name_); search && !search_help_id_.isEmpty())
      bind_attribute_help(search, search_help_id_);
  }
  menu.exec(mapToGlobal(rect().bottomLeft()));
}

}  // namespace vecto::ui::windows
