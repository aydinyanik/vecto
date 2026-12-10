#pragma once
// Nests the node-graph Add menu's modifier and generator nodes under Geometry ›
// Modifiers / Generators using the creation toolbar's shared catalog
// (vecto/core/modifier_menu_catalog.hpp). Graph-only Geometry nodes stay flat.
#include <QString>

#include <array>
#include <string_view>
#include <vector>

class QAction;
class QMenu;

namespace vecto::ui::windows {

class NodeGraphAddMenuCatalog final {
 public:
  explicit NodeGraphAddMenuCatalog(QMenu& geometry);
  // The menu a Geometry node keyed by `key` (modifier native type or graph node
  // type id) belongs in: a catalog group, "Other" for an uncatalogued modifier
  // node, or nullptr for a graph-only node that stays in Geometry itself.
  [[nodiscard]] QMenu* menu_for(std::string_view key, bool modifier_node);
  // Records an action added to menu_for(key) so finish() can order it.
  void place(std::string_view key, QAction* action);
  // Orders every group by catalog position with its separators and hides empty menus.
  void finish();
  // Explains how a node differs from a similarly named one (empty when none).
  [[nodiscard]] static QString hint(std::string_view key);

 private:
  struct Placed {
    std::size_t order;
    QAction* action;
  };
  QMenu* modifiers_{};
  QMenu* generators_{};
  QMenu* other_{};
  std::vector<QMenu*> groups_;
  std::vector<std::vector<Placed>> placed_;
  std::vector<Placed> other_placed_;
};

}  // namespace vecto::ui::windows
