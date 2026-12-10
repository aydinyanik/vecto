// The ordinary canvas menu of an object (product_canvas_path_interaction.cpp's right-click), also the track marker
// menu's Canvas submenu (WRAP-A fix #20).
#include "object_context_menu.hpp"
#include "product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QAction>
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {
namespace {

QAction* submenu_action(QMenu& menu, const QString& name) {
  auto* submenu = menu.findChild<QMenu*>(name, Qt::FindDirectChildrenOnly);
  return submenu ? submenu->menuAction() : nullptr;
}

QAction* action_after(QMenu& menu, QAction* action) {
  const auto actions = menu.actions();
  const auto index = actions.indexOf(action);
  return index >= 0 && index + 1 < actions.size() ? actions[index + 1] : nullptr;
}

// Copy & Duplicate joins Create.
void reorder_object_canvas_menu(QMenu& menu, QAction* create) {
  auto* clipboard = submenu_action(menu, QStringLiteral("CopyDuplicateObjectMenu"));
  if (create && clipboard) {
    menu.removeAction(clipboard);
    menu.insertAction(action_after(menu, create), clipboard);
  }
}

}  // namespace

void ProductCanvas::populate_object_canvas_menu(QMenu& menu, QPointF view, core::Uuid top, const std::vector<core::Uuid>& targets,
                                                const std::function<void(QMenu&)>& extras) {
  const bool convertible = selection_convertible_to_curves(editor_);
  populate_background_menu(menu, view);
  if (editor_.session.document().find_group(top)) {
    auto* enter = menu.addAction(QStringLiteral("Enter Null"));
    connect(enter, &QAction::triggered, this, [this, view] { (void)enter_canvas_group(view); });
  }
  populate_default_object_menu(menu, editor_,
      [this] { submit_scene_and_overlays(); changed_(); }, failed_, nullptr,
      [this](const auto& id) { frame_item(id); }, paste_image_from_clipboard, constraints_menu_.data());
  if (convertible)
    add_convert_to_curves(menu, QStringLiteral("ConvertToCurvesCanvasAction"), [this] { convert_selection_to_curves(); });
  delete menu.findChild<QAction*>(QStringLiteral("PlaceArtboard"), Qt::FindDirectChildrenOnly);
  reorder_object_canvas_menu(menu, creation_menu_ ? creation_menu_->menuAction() : nullptr);
  if (extras) extras(menu);
  menu.addSeparator();
  for (const auto& target : targets) {
    auto* action = menu.addAction(QString::fromStdString(
        std::string(editor_.session.document().name_of(target))));
    connect(action, &QAction::triggered, this, [this, target] {
      (void)editor_.session.select(target, core::SelectionGesture::replace);
      changed_(); update_overlays();
    });
  }
}

}  // namespace vecto::ui::windows
