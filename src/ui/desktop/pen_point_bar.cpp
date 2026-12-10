#include "pen_point_bar.hpp"

#include "../system_cursor.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"

#include "vecto/core/editor_services.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <array>

namespace vecto_desktop {

using vecto::core::PathNodeAction;
using vecto::ui::system_cursor;
using vecto::ui::windows::set_icon_button;

namespace {
struct NodeActionButton final {
  PathNodeAction action;
  const char16_t* icon;
  const char* name;
  const char* tooltip;
};

constexpr std::array kNodeActions{
    NodeActionButton{PathNodeAction::sharp, u"angle", "Sharp", "Sharp: remove the handles"},
    NodeActionButton{PathNodeAction::unround_corner, u"corner-up-right", "UnroundCorner",
                     "Unround Corner: select both arc endpoints to restore their sharp intersection; preserve adjoining handles"},
    NodeActionButton{PathNodeAction::restore_live_corner, u"radius", "RestoreLiveCorner",
                     "Restore Live Corner: select both arc endpoints to recover an editable live corner with the same radius; preserve adjoining handles"},
    NodeActionButton{PathNodeAction::smooth, u"spline", "Smooth", "Smooth: align the handles"},
    NodeActionButton{PathNodeAction::break_handles, u"unlink", "BreakHandles", "Break handles: move them independently"},
    NodeActionButton{PathNodeAction::link_handles, u"link", "LinkHandles", "Link handles: keep them aligned"},
    NodeActionButton{PathNodeAction::equal_handles, u"equal", "EqualHandles", "Equal handles: aligned with equal length"},
    NodeActionButton{PathNodeAction::open_at_selected, u"scissors", "OpenAt", "Open the closed subpath at the point"},
    NodeActionButton{PathNodeAction::reverse_subpath, u"arrow-left-right", "Reverse", "Reverse the subpath direction"},
    NodeActionButton{PathNodeAction::add_after_selected, u"diamond-plus", "AddAfter", "Add a point after each selected point"},
    NodeActionButton{PathNodeAction::straighten_following_segment, u"slash", "Straighten",
                     "Straighten the segment after each selected point"},
    NodeActionButton{PathNodeAction::delete_selected, u"trash-2", "Delete", "Delete the selected points"},
};

QToolButton* point_button(QWidget* parent, const QString& name, QStringView icon, const QString& tooltip) {
  auto* button = new QToolButton(parent);
  button->setObjectName(QStringLiteral("PenPoint") + name);
  button->setAutoRaise(true);
  button->setFixedSize(28, 28);
  set_icon_button(button, icon, tooltip, {18, 18});
  button->setAccessibleName(tooltip);
  return button;
}
}  // namespace

PenPointBar::PenPointBar(DesktopShell& shell, QWidget* parent) : QFrame(parent), shell_(shell) {
  setObjectName(QStringLiteral("PenPointContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(system_cursor(Qt::ArrowCursor));
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(8, 2, 8, 2);
  row->setSpacing(2);
  row->addWidget(new QLabel(QStringLiteral("Points"), this));
  for (const auto& entry : kNodeActions) {
    auto* button = point_button(this, QString::fromLatin1(entry.name), entry.icon, QString::fromLatin1(entry.tooltip));
    connect(button, &QToolButton::clicked, this, [this, action = entry.action] {
      shell_.canvas().complete_point_command(shell_.editor().paths.edit_selected_path_nodes(action));
    });
    node_actions_.push_back(button);
    row->addWidget(button);
  }
  row->addSpacing(10);
  bind_nulls_ = point_button(this, QStringLiteral("BindNulls"), u"bone",
                             QStringLiteral("Bind Points to Nulls (Position / Rotation / Scale)"));
  connect(bind_nulls_, &QToolButton::clicked, this, [this] {
    shell_.canvas().complete_point_command(shell_.editor().paths.bind_selected_points_to_nulls());
  });
  row->addWidget(bind_nulls_);
  set_key_ = point_button(this, QStringLiteral("SetKey"), u"diamond", QStringLiteral("Set Key on Point"));
  connect(set_key_, &QToolButton::clicked, this, [this] {
    shell_.canvas().complete_point_command(shell_.canvas().set_point_keys());
  });
  row->addWidget(set_key_);
  hide();
}

void PenPointBar::sync(bool pen_active) {
  auto& editor = shell_.editor();
  const bool points_selected = pen_active && !editor.paths.pen_session() &&
      std::ranges::any_of(editor.session.selected_path_components(), [](const auto& point) {
        return point.component == vecto::core::PathComponent::anchor;
      });
  setVisible(points_selected);
  if (!points_selected) return;
  const bool editable = !editor.session.transaction_active();
  for (auto* button : node_actions_) button->setEnabled(editable);
  bind_nulls_->setEnabled(editable && editor.paths.can_bind_selected_points_to_nulls());
  set_key_->setEnabled(editable && !editor.paths.path_point_animation_addresses(false).empty());
}

}  // namespace vecto_desktop
