#pragma once

class QMenu;
class QString;
class QWidget;

namespace vecto::ui::windows {

// Searches the completed menu tree while retaining its canonical actions. An
// action's "vectoSearchText" property adds keywords matched with its text.
// Returns the search field, which `menu` owns.
QWidget* add_menu_search(QMenu& menu, const QString& object_name,
                         const QString& placeholder, const QString& accessible_name);

}  // namespace vecto::ui::windows
