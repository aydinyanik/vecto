#include "path_point_animation_menu.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/path_commands.hpp"

namespace vecto::ui::windows {

void append_path_point_binding_action(QMenu& menu, QWidget* canvas, core::EditorServices& editor,
    std::function<void()> changed, std::function<void(QString)> failed) {
  auto* action = menu.addAction(QStringLiteral("Bind Points to Nulls (Position / Rotation / Scale)"));
  action->setObjectName(QStringLiteral("BindPointsToNulls"));
  action->setEnabled(editor.paths.can_bind_selected_points_to_nulls());
  QObject::connect(action, &QAction::triggered, canvas,
      [canvas, &editor, changed = std::move(changed), failed = std::move(failed)] {
    ui::run_field_menu_command(canvas, canvas, [&editor, changed, failed] {
      const auto result = editor.paths.bind_selected_points_to_nulls();
      if (result.ok) changed();
      else failed(QString::fromStdString(result.message));
    });
  });
}

void append_path_point_animation_menu(QMenu& menu, QWidget* canvas, bool enabled,
    std::function<core::ActionResult()> set_key, std::function<void()> changed,
    std::function<void(QString)> failed) {
  auto* animation = menu.addMenu(QStringLiteral("Animation"));
  animation->setObjectName(QStringLiteral("pathPointAnimationMenu"));
  auto* action = animation->addAction(QStringLiteral("Set Key on Point"));
  action->setObjectName(QStringLiteral("pathPointSetKey"));
  action->setEnabled(enabled);
  QObject::connect(action, &QAction::triggered, canvas,
      [canvas, set_key = std::move(set_key), changed = std::move(changed), failed = std::move(failed)] {
    ui::run_field_menu_command(canvas, canvas, [set_key, changed, failed] {
      const auto result = set_key();
      if (result.ok) changed();
      else failed(QString::fromStdString(result.message));
    });
  });
}

}  // namespace vecto::ui::windows
