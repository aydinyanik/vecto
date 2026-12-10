#pragma once
#include "vecto/core/document_value_types.hpp"
#include <QtWidgets/QWidget>
#include <vector>
#include <functional>
class QPushButton;
class QMenu;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class HierarchyTree;
void add_setup_package_actions(QMenu&, std::function<void()> contents,
    std::function<void()> interface, std::function<void()> unpack);
// Transient navigation over the production Object Manager, never document intent.
class SetupPackageNavigation final : public QWidget {
 public:
  SetupPackageNavigation(core::EditorServices&, HierarchyTree&, QWidget* parent = nullptr);
  void enter(const core::Uuid& owner);
  void refresh();
  std::function<void()> selection_changed;
 private:
  void leave();
  core::EditorServices& editor_;
  HierarchyTree& tree_;
  QPushButton* back_{};
  std::vector<core::Uuid> path_;
};
}
