#include "physics_multithreading_control.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics.hpp"
#include "brush_panel.hpp"

namespace vecto::ui::windows {

PhysicsMultithreadingControl::PhysicsMultithreadingControl(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, bool selected_worlds, QWidget* parent)
  : QWidget(parent), editor_(editor), selected_worlds_(selected_worlds) {
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  field_ = new MixedStateCheckBox(QStringLiteral("Use Multithreading"), this,
                                core::PhysicsWorldIntent{}.multithreading);
  field_->setObjectName(QStringLiteral("physics.world.multithreading"));
  field_->setAccessibleName(QStringLiteral("Use Multithreading"));
  authored_property_key(editor_, "physics.world.multithreading", changed, failed, field_, this, false);
  layout->addWidget(field_);
  connect(field_, &QCheckBox::clicked, this, [this, changed, failed](bool enabled) {
    const auto result = editor_.physics.edit_physics_multithreading(targets(), enabled);
    if (!result.ok) failed(QString::fromStdString(result.message));
    changed(); refresh();
  });
  refresh();
}

void PhysicsMultithreadingControl::refresh() {
  const auto boards = targets();
  bool first = true, value = core::PhysicsWorldIntent{}.multithreading, mixed = false;
  std::size_t eligible{};
  for (const auto& id : boards) {
    const auto* board = editor_.session.document().find_artboard(id);
    if (!board || board->locks.contains(core::LockScope::full_branch) ||
        board->locks.contains(core::LockScope::transform)) continue;
    ++eligible;
    const auto* world = editor_.session.document().physics.physics_world(id);
    const bool next = world ? world->multithreading : core::PhysicsWorldIntent{}.multithreading;
    if (first) { value = next; first = false; } else mixed |= next != value;
  }
  const QSignalBlocker block(field_);
  field_->setCheckState(mixed ? Qt::PartiallyChecked : value ? Qt::Checked : Qt::Unchecked);
  field_->setEnabled(eligible != 0);
  field_->setToolTip(QStringLiteral("Use parallel Box2D and soft-body material solving. Changing this restarts the simulation. "
      "Saved per artboard; cannot be keyframed. %1 of %2 artboard(s) editable.")
      .arg(qulonglong(eligible)).arg(qulonglong(boards.size())));
}

std::vector<core::Uuid> PhysicsMultithreadingControl::targets() const {
  return selected_worlds_ ? editor_.physics.physics_world_targets() : std::vector{editor_.session.active_artboard_id()};
}

}  // namespace vecto::ui::windows
