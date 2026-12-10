#pragma once

#include "physics_bake_dialog.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
struct PhysicsMenuCallbacks final {
  std::function<void()> changed;
  std::function<void(QString)> status;
  std::function<void()> show_attributes;
  std::function<core::CreationMode()> creation_mode;
  std::function<bool()> collision_shapes_visible;
  std::function<void(bool)> set_collision_shapes_visible;
};

// Create, Object Manager and canvas menus all host this same menu/action set.
class PhysicsMenu final : public QMenu {
 public:
  PhysicsMenu(core::EditorServices& editor, PhysicsMenuCallbacks callbacks, QWidget* parent = nullptr);

  void refresh_context();

 private:
  core::CreationMode creation_mode() const;
  QAction* command(QMenu& menu, const QString& label, const QString& name,
                   std::function<core::ActionResult()> execute, bool attributes = false);
  core::EditorServices& editor_;
  PhysicsMenuCallbacks callbacks_;
  QMenu *forces_{}, *constraints_{};
  QAction *rigid_{}, *static_{}, *soft_{}, *rope_{}, *fluid_{}, *granular_{}, *pins_{}, *attachment_{};
  QAction *bake_{}, *unbake_{}, *reset_{}, *clones_{}, *collision_{}, *mesh_{};
  std::vector<std::pair<core::ConstraintKind, QAction*>> constraint_actions_;
};
} // namespace vecto::ui::windows
