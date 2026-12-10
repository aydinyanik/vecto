#pragma once
// The dockable Create toolbar: one category button per creation family
// (Objects, Modifiers, Generators, Effectors, Fields, FX). The window fills each
// category's popup menu with its creation actions.
#include <QtWidgets/QFrame>

#include <array>

namespace vecto::ui::windows { class CreationCategoryButton; }

namespace vecto_desktop {

class CreationBar final : public QFrame {
 public:
  using Categories = std::array<vecto::ui::windows::CreationCategoryButton*, 6>;
  explicit CreationBar(QWidget* parent);

  [[nodiscard]] const Categories& categories() const noexcept { return categories_; }
  // Lays the categories out in a row once the docks exist.
  void arrange();
  // Menus open downward once nothing docked sits above the toolbar.
  void set_popup_downward(bool downward);

 private:
  Categories categories_{};
};

}  // namespace vecto_desktop
