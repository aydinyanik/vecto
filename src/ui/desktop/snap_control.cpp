#include "snap_control.hpp"

#include "../numeric_field.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/menu_button.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/application/workspace.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/perspective.hpp"

#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QWidgetAction>

namespace vecto_desktop {

SnapControl::SnapControl(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()) {
  setObjectName(QStringLiteral("SnappingControl"));
  setFixedSize(54, 28);  // its two buttons are placed by hand below
  setProperty("snapEnabled", shell_.workspace().snap_preferences.enabled);
  snap_button_ = new QToolButton(this);
  snap_button_->setObjectName(QStringLiteral("SnappingToggle"));
  snap_button_->setIcon(vecto::ui::windows::ui_icon(
      u"magnet", {16, 16}, QByteArrayLiteral("#D9DBD4"), devicePixelRatioF()));
  snap_button_->setIconSize({16, 16});
  snap_button_->setToolButtonStyle(Qt::ToolButtonIconOnly);
  snap_button_->setCheckable(true);
  snap_button_->setAccessibleName(QStringLiteral("Toggle snapping"));
  snap_button_->setToolTip(QStringLiteral("Toggle snapping"));
  snap_menu_button_ = new QToolButton(this);
  snap_menu_button_->setObjectName(QStringLiteral("SnappingMenuButton"));
  snap_menu_button_->setIcon(vecto::ui::windows::ui_icon(
      u"chevron-down", {14, 14}, QByteArrayLiteral("#D9DBD4"), devicePixelRatioF()));
  snap_menu_button_->setIconSize({14, 14});
  // The chevron is an explicit Lucide icon; suppress Qt's second corner indicator.
  snap_menu_button_->setStyleSheet(QStringLiteral(
      "QToolButton::menu-indicator{image:none;width:0px;height:0px;}"));
  snap_menu_button_->setPopupMode(QToolButton::InstantPopup);
  snap_menu_button_->setAccessibleName(QStringLiteral("Snapping options"));
  snap_menu_button_->setToolTip(QStringLiteral("Snapping options"));
  snap_menu_ = new QMenu(snap_menu_button_);
  snap_menu_->setAccessibleName(QStringLiteral("Snapping options"));
  snap_menu_->setToolTipsVisible(true);
  connect(snap_menu_, &QMenu::aboutToShow, this, [this] {
    QTimer::singleShot(0, snap_menu_, [this] {
      const QSize menu_size = snap_menu_->width() > 0 ? snap_menu_->size() : snap_menu_->sizeHint();
      snap_menu_->move(vecto::ui::windows::right_aligned_popup_position(*this, menu_size));
    });
  });
  const auto apply_snap_preferences = [this](vecto::core::SnapPreferences preferences) {
    shell_.workspace().snap_preferences = vecto::core::normalized_snap_preferences(preferences);
    shell_.canvas().set_snap_preferences(shell_.workspace().snap_preferences);
    shell_.persist_layout();
    sync_panels();
  };
  connect(snap_button_, &QToolButton::clicked, this,
          [this, apply_snap_preferences](bool checked) {
    auto preferences = shell_.workspace().snap_preferences;
    preferences.enabled = checked;
    apply_snap_preferences(preferences);
  });
  for (const bool enabled : {true, false}) {
    auto* action = snap_menu_->addAction(enabled ? QStringLiteral("All") : QStringLiteral("None"));
    action->setObjectName(enabled ? QStringLiteral("SnapAll") : QStringLiteral("SnapNone"));
    connect(action, &QAction::triggered, this, [this, apply_snap_preferences, enabled] {
      auto preferences = shell_.workspace().snap_preferences;
      preferences.enabled = preferences.points = preferences.curve_midpoints =
          preferences.tangents = preferences.curves = preferences.object_centers =
          preferences.object_bounds = preferences.object_spacing = preferences.padding =
          preferences.layout_guides = preferences.text_baselines = preferences.grid =
          preferences.joints = preferences.bones =
          preferences.orthogonal = preferences.angles = enabled;
      apply_snap_preferences(preferences);
    });
  }
  snap_menu_->addSeparator();
  const auto add_snap_toggle = [this, apply_snap_preferences](
      const char* key, const QString& label,
      bool vecto::core::SnapPreferences::*member) {
    auto* action = snap_menu_->addAction(label);
    action->setCheckable(true);
    snap_actions_.emplace(key, action);
    connect(action, &QAction::toggled, this,
            [this, apply_snap_preferences, member](bool checked) {
      if (shell_.syncing()) return;
      auto preferences = shell_.workspace().snap_preferences;
      preferences.*member = checked;
      apply_snap_preferences(preferences);
    });
  };
  add_snap_toggle("points", QStringLiteral("Point snapping"),
                  &vecto::core::SnapPreferences::points);
  add_snap_toggle("midpoints", QStringLiteral("Curve midpoints"),
                  &vecto::core::SnapPreferences::curve_midpoints);
  add_snap_toggle("tangents", QStringLiteral("Tangents"),
                  &vecto::core::SnapPreferences::tangents);
  add_snap_toggle("curves", QStringLiteral("Curves"),
                  &vecto::core::SnapPreferences::curves);
  add_snap_toggle("centers", QStringLiteral("Object centers"),
                  &vecto::core::SnapPreferences::object_centers);
  add_snap_toggle("bounds", QStringLiteral("Object bounds"),
                  &vecto::core::SnapPreferences::object_bounds);
  add_snap_toggle("spacing", QStringLiteral("Equal spacing"),
                  &vecto::core::SnapPreferences::object_spacing);
  add_snap_toggle("padding", QStringLiteral("Padding snapping"),
                  &vecto::core::SnapPreferences::padding);
  add_snap_toggle("joints", QStringLiteral("Joints"), &vecto::core::SnapPreferences::joints);
  snap_actions_.at("joints")->setObjectName(QStringLiteral("SnapJoints"));
  snap_actions_.at("joints")->setToolTip(vecto::ui::windows::attribute_action_tooltip(QStringLiteral("snap.joints")));
  add_snap_toggle("bones", QStringLiteral("Bones"), &vecto::core::SnapPreferences::bones);
  snap_actions_.at("bones")->setObjectName(QStringLiteral("SnapBones"));
  snap_actions_.at("bones")->setToolTip(vecto::ui::windows::attribute_action_tooltip(QStringLiteral("snap.bones")));
  add_snap_toggle("layout-guides", QStringLiteral("Layout guides"),
                  &vecto::core::SnapPreferences::layout_guides);
  snap_actions_.at("layout-guides")->setObjectName(QStringLiteral("SnapLayoutGuides"));
  add_snap_toggle("grid", QStringLiteral("Grid snapping"),
                  &vecto::core::SnapPreferences::grid);
  snap_menu_->addSeparator();
  add_snap_toggle("orthogonal", QStringLiteral("Orthogonal (Shift)"),
                  &vecto::core::SnapPreferences::orthogonal);
  add_snap_toggle("angles", QStringLiteral("Angle snapping (Ctrl temporarily)"),
                  &vecto::core::SnapPreferences::angles);
  add_snap_toggle("show-grid", QStringLiteral("Show background grid"),
                  &vecto::core::SnapPreferences::show_grid);
  auto add_snap_number = [this, apply_snap_preferences](
      const QString& label, double minimum, double maximum, double value,
      bool grid_size) {
    auto* action = new QWidgetAction(snap_menu_);
    auto* row = new QWidget(snap_menu_);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(8, 3, 8, 3);
    layout->addWidget(new QLabel(label, row));
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(row);
    field->setRange(minimum, maximum);
    field->setDecimals(grid_size ? 1 : 2);
    field->setValue(value);
    field->setSuffix(grid_size ? QStringLiteral(" px") : QStringLiteral("°"));
    field->setAccessibleName(label);
    layout->addWidget(field);
    action->setDefaultWidget(row);
    snap_menu_->addAction(action);
    connect(field, &QDoubleSpinBox::valueChanged, this,
            [this, apply_snap_preferences, grid_size](double next) {
      if (shell_.syncing()) return;
      if (grid_size && uses_perspective_grid()) {
        editor_.perspective.set_perspective_grid_size(next);
        QSettings().setValue(QStringLiteral("view/perspectiveGridSize"), next);
        shell_.canvas().submit_scene(); sync_panels();
        return;
      }
      auto preferences = shell_.workspace().snap_preferences;
      if (grid_size) preferences.grid_size = next;
      else preferences.angle_increment_degrees = next;
      apply_snap_preferences(preferences);
    });
    if (grid_size) snap_grid_size_ = field;
    else snap_angle_increment_ = field;
  };
  add_snap_number(QStringLiteral("Grid size"), 1.0, 10'000.0,
                  shell_.workspace().snap_preferences.grid_size, true);
  add_snap_number(QStringLiteral("Angle step"), 0.1, 180.0,
                  shell_.workspace().snap_preferences.angle_increment_degrees, false);
  snap_menu_button_->setMenu(snap_menu_);
  snap_button_->setGeometry(1, 1, 32, 26);
  snap_menu_button_->setGeometry(33, 1, 20, 26);
}

void SnapControl::register_action(const char* key, QAction* action) { snap_actions_.emplace(key, action); }

void SnapControl::sync() {
  const auto& snap = shell_.workspace().snap_preferences;
  snap_button_->setChecked(snap.enabled);
  if (property("snapEnabled").toBool() != snap.enabled) {
    setProperty("snapEnabled", snap.enabled);
    style()->unpolish(this);
    style()->polish(this);
    for (auto* button : {snap_button_, snap_menu_button_}) {
      button->style()->unpolish(button);
      button->style()->polish(button);
      button->update();
    }
    update();
  }
  const auto check = [this](const char* key, bool value) {
    const auto found = snap_actions_.find(key);
    if (found != snap_actions_.end()) found->second->setChecked(value);
  };
  check("points", snap.points); check("midpoints", snap.curve_midpoints);
  check("tangents", snap.tangents); check("curves", snap.curves);
  check("centers", snap.object_centers); check("bounds", snap.object_bounds);
  check("spacing", snap.object_spacing); check("padding", snap.padding);
  check("joints", snap.joints); check("bones", snap.bones);
  check("layout-guides", snap.layout_guides);
  check("grid", snap.grid);
  check("orthogonal", snap.orthogonal); check("angles", snap.angles);
  check("show-grid", snap.show_grid); check("rulers", snap.show_rulers);
  check("show-layout-guides", snap.show_layout_guides);
  if (snap_grid_size_) {
    const bool perspective = uses_perspective_grid();
    snap_grid_size_->setDecimals(perspective ? 2 : 1);
    snap_grid_size_->setSuffix(perspective ? QStringLiteral(" units") : QStringLiteral(" px"));
    snap_grid_size_->setToolTip(perspective
        ? QStringLiteral("Perspective grid cell spacing, shared with Grid Size in Attributes")
        : QStringLiteral("Artboard grid spacing"));
    snap_grid_size_->setValue(perspective ? shell_.editor().perspective.perspective_grid_size() : snap.grid_size);
  }
  if (snap_angle_increment_)
    snap_angle_increment_->setValue(snap.angle_increment_degrees);
}

bool SnapControl::uses_perspective_grid() const {
  return shell_.editor().perspective.drawing_plane().has_value() || (shell_.editor().session.selection().primary &&
      vecto::core::perspective_ancestor(shell_.editor().session.displayed_document(), *shell_.editor().session.selection().primary,
          vecto::core::PerspectiveRole::plane).has_value());
}

void SnapControl::sync_panels() { shell_.sync_panels({}); }

}  // namespace vecto_desktop
