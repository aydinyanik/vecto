#pragma once
// The bone tools of the context toolbar's actions row, shown while Bones are selected:
// Mirror (the selected Bones), Mirror Hierarchy (and every Bone below them), Divide,
// Reverse and Dissolve (DrawingLayerCommands bone tools; the mirror line follows Mirror Bones'
// settings).
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

class QToolButton;

namespace vecto_desktop {

class BoneQuickActions final : public QFrame {
 public:
  BoneQuickActions(DesktopShell& shell, QWidget* parent);
  // Shown while the selection holds a Bone.
  void sync();

 private:
  DesktopShell& shell_;
  QToolButton *mirror_{}, *mirror_hierarchy_{}, *divide_{}, *reverse_{}, *dissolve_{};
};

}  // namespace vecto_desktop
