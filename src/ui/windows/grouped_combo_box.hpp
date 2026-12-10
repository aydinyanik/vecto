#pragma once

#include <QtWidgets/QComboBox>

namespace vecto::ui::windows {

// Standard combo face whose popup nests items under submenus. An item's
// group_role QStringList is its submenu path (menus appear in first-appearance
// order) and menu_text_role its label there; ungrouped items stay at the top
// level. A deepest group holding a single item collapses into its parent and
// shows the full item text. Indices, item data and currentIndexChanged/activated
// keep ordinary QComboBox semantics.
class GroupedComboBox final : public QComboBox {
 public:
  static constexpr int group_role=Qt::UserRole+1;
  static constexpr int menu_text_role=Qt::UserRole+2;
  // Extra keywords the popup search matches, e.g. a standard's catalog name.
  static constexpr int search_text_role=Qt::UserRole+3;
  using QComboBox::QComboBox;
  // Adds the shared menu search field to the grouped popup; help_id registers its tooltip.
  void setMenuSearch(QString object_name, QString placeholder, QString accessible_name, QString help_id);
  void showPopup() override;

 private:
  QString search_object_name_;
  QString search_placeholder_;
  QString search_accessible_name_;
  QString search_help_id_;
};

}  // namespace vecto::ui::windows
