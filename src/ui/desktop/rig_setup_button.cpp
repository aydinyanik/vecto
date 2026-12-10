#include "rig_setup_button.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/rig_binding_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/product_dialog.hpp"
#include "../windows/ui_icons.hpp"

#include <QtGui/QFontMetrics>
#include <QtGui/QActionGroup>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <optional>
#include <type_traits>

namespace vecto_desktop {
namespace {
constexpr int kRowTop = 8, kRowHeight = 48;  // the upper row's Fill and Stroke slot
constexpr int kSettingsWidth = 22;            // Mirror Bones' settings arrow
constexpr int kLowerRowTop = 8, kLowerRowHeight = 28, kLowerRowPadding = 10;  // the actions bar's controls

// Moves `button` under `row`, keeping whether it is shown.
void adopt(QWidget& button, QWidget& row) {
  if (button.parentWidget() == &row) return;
  const bool shown = !button.isHidden();
  button.setParent(&row);
  button.setVisible(shown);
}

bool only_bones(vecto::core::EditorServices& editor) {
  const auto& selected = editor.session.selection().ordered;
  return !selected.empty() && std::ranges::all_of(selected, [&](const auto& id) {
    return vecto::core::bone_of(editor.session.document(), id) != nullptr;
  });
}
}  // namespace

RigSetupButton::RigSetupButton(DesktopShell& shell, QWidget& context) : QObject(&context), shell_(shell) {
  button_ = new QPushButton(QStringLiteral("Setup Mode"), &context);
  button_->setObjectName(QStringLiteral("rigSetupModeButton"));
  button_->setCheckable(true);
  button_->setFocusPolicy(Qt::NoFocus);
  button_->setToolTip(QStringLiteral(
      "Setup Mode · edit the rig instead of posing it: Bones show without animation, constraints or bindings, "
      "never key, and keep their children in place. Leaving updates the bindings."));
  button_->hide();
  connect(button_, &QPushButton::clicked, this, [this](bool checked) {
    auto& rig = shell_.editor().drawing_layers;
    const auto result = rig.set_rig_setup_mode(checked);
    if (!result.ok) {
      shell_.show_warning(QString::fromStdString(result.message));
    } else if (!checked && rig.rig_guide()) {
      // A template fitted to artwork: its joints are placed, so offer to bind it.
      if (vecto::ui::windows::confirm_action(button_->window(), QStringLiteral("Bind Artwork"),
              QStringLiteral("Bind the fitted artwork to the rig? Each part gets automatic weights, which you can paint "
                             "afterwards."), QStringLiteral("Bind"))) {
        if (const auto bound = rig.bind_rig_guide(); !bound.ok) shell_.show_warning(QString::fromStdString(bound.message));
      } else {
        rig.end_rig_guide();
      }
    }
    shell_.canvas().submit_scene();
    shell_.sync_panels({});
  });
  mirror_posing_ = new QPushButton(QStringLiteral("Mirror Posing"), &context);
  mirror_posing_->setObjectName(QStringLiteral("rigMirrorPosingButton"));
  mirror_posing_->setCheckable(true);
  mirror_posing_->setFocusPolicy(Qt::NoFocus);
  mirror_posing_->hide();
  connect(mirror_posing_, &QPushButton::clicked, this, [this](bool checked) {
    shell_.editor().drawing_layers.set_rig_mirror_posing(checked);
    sync();
  });
  mirror_bones_ = new QPushButton(QStringLiteral("Mirror Bones"), &context);
  mirror_bones_->setObjectName(QStringLiteral("rigMirrorBonesButton"));
  mirror_bones_->setCheckable(true);
  mirror_bones_->setFocusPolicy(Qt::NoFocus);
  mirror_bones_->setToolTip(QStringLiteral(
      "Mirror Bones · a Bone you draw or Alt-drag off the root Bone's line gets a mirrored partner on the other "
      "side, and duplicating one side duplicates the other. In Setup Mode, editing one side of a pair mirrors onto "
      "the other only while this is on, and Divide, Dissolve and Reverse take the other side along."));
  mirror_bones_->hide();
  connect(mirror_bones_, &QPushButton::clicked, this, [this](bool checked) {
    shell_.editor().drawing_layers.set_rig_mirror_bones(checked);
    sync();
    shell_.canvas().update_overlays();
  });
  mirror_settings_ = new QToolButton(&context);
  mirror_settings_->setObjectName(QStringLiteral("rigMirrorBonesSettings"));
  mirror_settings_->setFocusPolicy(Qt::NoFocus);
  // Vecto's dropdown chevron (as Pivot's): the menu opens on click, without Qt's own arrow.
  mirror_settings_->setIcon(vecto::ui::windows::ui_icon(u"chevron-down", {14, 14}, QByteArrayLiteral("#D9DBD4"),
                                                        mirror_settings_->devicePixelRatioF()));
  mirror_settings_->setIconSize({14, 14});
  mirror_settings_->setToolTip(QStringLiteral("Mirror Bones settings · axis, centre and side names"));
  mirror_settings_->setAccessibleName(QStringLiteral("Mirror Bones settings"));
  auto* settings = new QMenu(mirror_settings_);
  using Settings = vecto::core::RigMirrorSettings;
  const auto section = [&](const QString& title, auto member, std::initializer_list<std::pair<QString, int>> items) {
    settings->addSection(title);
    auto* group = new QActionGroup(settings);
    for (const auto& [text, value] : items) {
      auto* action = settings->addAction(text);
      action->setCheckable(true);
      group->addAction(action);
      connect(action, &QAction::triggered, this, [this, member, value] {
        auto next = shell_.editor().drawing_layers.rig_mirror_settings();
        next.*member = static_cast<std::remove_reference_t<decltype(next.*member)>>(value);
        shell_.editor().drawing_layers.set_rig_mirror_settings(next);
        shell_.canvas().update_overlays();
      });
      connect(settings, &QMenu::aboutToShow, action, [this, action, member, value] {
        action->setChecked(int(shell_.editor().drawing_layers.rig_mirror_settings().*member) == value);
      });
    }
  };
  section(QStringLiteral("Mirror Axis"), &Settings::axis,
          {{QStringLiteral("Vertical (left ↔ right)"), int(Settings::Axis::vertical)},
           {QStringLiteral("Horizontal (top ↔ bottom)"), int(Settings::Axis::horizontal)}});
  section(QStringLiteral("Center"), &Settings::center,
          {{QStringLiteral("Root Bone"), int(Settings::Center::root)},
           {QStringLiteral("Artboard Center"), int(Settings::Center::artboard)}});
  section(QStringLiteral("Side Names"), &Settings::naming,
          {{QStringLiteral("Bone L / Bone R"), int(Settings::Naming::suffix_space)},
           {QStringLiteral("Bone.L / Bone.R"), int(Settings::Naming::suffix_dot)},
           {QStringLiteral("Bone_L / Bone_R"), int(Settings::Naming::suffix_underscore)},
           {QStringLiteral("L Bone / R Bone"), int(Settings::Naming::prefix_space)},
           {QStringLiteral("Keep Names"), int(Settings::Naming::none)}});
  connect(mirror_settings_, &QToolButton::clicked, this, [this, settings] {
    settings->popup(mirror_settings_->mapToGlobal(QPoint(0, mirror_settings_->height() + 2)));
  });
  mirror_settings_->hide();
  bind_ = new QPushButton(QStringLiteral("Bind"), &context);
  bind_->setObjectName(QStringLiteral("rigBindButton"));
  bind_->setFocusPolicy(Qt::NoFocus);
  bind_->setToolTip(QStringLiteral("Bind the selected artwork to the selected Bones; choose how it bends"));
  auto* methods = new QMenu(bind_);
  // Include Bones Below (on by default): the artwork and a root Bone bind the whole rig.
  auto* hierarchy = new QAction(QStringLiteral("Include Bones Below"), methods);
  hierarchy->setObjectName(QStringLiteral("rigBindHierarchy"));
  hierarchy->setCheckable(true);
  hierarchy->setChecked(true);
  hierarchy->setToolTip(QStringLiteral("Bind to the selected Bones and every Bone below them, so selecting the root "
                                       "Bone binds the whole rig"));
  const auto method = [&](const QString& text, const QString& tip, std::optional<vecto::core::RigBindingMethod> value) {
    auto* action = methods->addAction(text);
    action->setToolTip(tip);
    connect(action, &QAction::triggered, this, [this, value, hierarchy] {
      const auto result = shell_.editor().drawing_layers.bind_to_bones(value, hierarchy->isChecked());
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      shell_.canvas().submit_scene();
      shell_.sync_panels({});
    });
  };
  methods->setToolTipsVisible(true);
  method(QStringLiteral("Mesh"), QStringLiteral("A shape-keeping mesh each Bone holds along its length: no weights to paint"),
         vecto::core::RigBindingMethod::mesh);
  method(QStringLiteral("Weighted"), QStringLiteral("Automatic weights you can paint"), vecto::core::RigBindingMethod::weighted);
  method(QStringLiteral("Curve Follow"), QStringLiteral("Bend along one parent-to-child line of Bones"),
         vecto::core::RigBindingMethod::curve_follow);
  method(QStringLiteral("Automatic"), QStringLiteral("Curve Follow for one line of Bones, else Weighted"), std::nullopt);
  methods->addSeparator();
  methods->addAction(hierarchy);
  bind_->setMenu(methods);
  bind_->hide();
}

bool RigSetupButton::bindable() const {
  auto& editor = shell_.editor();
  const auto& selected = editor.session.selection().ordered;
  const auto& document = editor.session.document();
  const auto bone = [&](const auto& id) { return vecto::core::bone_of(document, id) != nullptr; };
  // Artwork, not the bindings themselves.
  const auto artwork = [&](const auto& id) {
    const auto* bend = document.find_bend(id);
    return !bone(id) && !(bend && bend->kind == vecto::core::DeformerKind::rig_binding);
  };
  return std::ranges::any_of(selected, bone) && std::ranges::any_of(selected, artwork);
}

bool RigSetupButton::replaces_appearance() const { return only_bones(shell_.editor()); }

void RigSetupButton::sync() {
  auto& rig = shell_.editor().drawing_layers;
  const bool on = rig.rig_setup_mode();
  button_->setChecked(on);
  const bool visible = on || replaces_appearance();
  const bool mirror = rig.rig_mirror_posing() || rig.selection_symmetric();
  mirror_posing_->setChecked(rig.rig_mirror_posing());
  mirror_bones_->setChecked(rig.rig_mirror_bones());
  // In Setup Mode, Mirror Bones decides whether paired edits mirror.
  mirror_posing_->setEnabled(!on);
  mirror_posing_->setToolTip(on ? QStringLiteral("In Setup Mode, Mirror Bones decides whether a symmetric pair's edits mirror")
                                : QStringLiteral("Mirror Posing · posing one side of a symmetric pair poses (and keys) "
                                                 "the other side too. Bone settings, weights and paths always mirror."));
  const bool bind = bindable();
  if (visible == button_->isHidden() || mirror == mirror_posing_->isHidden() || visible == mirror_bones_->isHidden() ||
      bind == bind_->isHidden()) {
    button_->setVisible(visible);
    mirror_bones_->setVisible(visible);
    mirror_settings_->setVisible(visible);
    mirror_posing_->setVisible(mirror);
    bind_->setVisible(bind);
    shell_.apply_layout();
  }
  if (visible) button_->raise(), mirror_bones_->raise(), mirror_settings_->raise();
  if (bind) bind_->raise();
  if (mirror) mirror_posing_->raise();
}

void RigSetupButton::place(int context_width, QWidget* lower_row, std::optional<int> lower_row_x) {
  // The actions bar below the canvas holds them while the upper row is taken.
  if (!lower_row) lower_row_x.reset();
  QWidget& row = lower_row_x ? *lower_row : *static_cast<QWidget*>(parent());
  for (QWidget* button : {static_cast<QWidget*>(button_), static_cast<QWidget*>(mirror_bones_),
                          static_cast<QWidget*>(mirror_settings_), static_cast<QWidget*>(mirror_posing_)})
    adopt(*button, row);
  if (lower_row_x) {
    // Compact, in the order they read in the upper row.
    const auto fit = [](QWidget& button, const QString& text) {
      return button.fontMetrics().horizontalAdvance(text) + 2 * kLowerRowPadding;
    };
    int x = *lower_row_x;
    const auto next = [&](QWidget& button, int width, int gap) {
      if (button.isHidden()) return;
      button.setGeometry(x, kLowerRowTop, width, kLowerRowHeight);
      x += width + gap;
    };
    next(*button_, fit(*button_, button_->text()), 6);
    next(*mirror_bones_, fit(*mirror_bones_, mirror_bones_->text()), 0);
    next(*mirror_settings_, kSettingsWidth, 6);
    next(*mirror_posing_, fit(*mirror_posing_, mirror_posing_->text()), 6);
    return;
  }
  // Each label keeps its size; the buttons grow to the row's height with equal padding all round.
  const int padding = (kRowHeight - button_->fontMetrics().height()) / 2;
  const int width = button_->fontMetrics().horizontalAdvance(button_->text()) + 2 * padding;
  const int mirror_width = mirror_posing_->fontMetrics().horizontalAdvance(mirror_posing_->text()) + 2 * padding;
  const int bones_width = mirror_bones_->fontMetrics().horizontalAdvance(mirror_bones_->text()) + 2 * padding;
  const bool mirror = !mirror_posing_->isHidden(), setup = !button_->isHidden();
  if (replaces_appearance()) {
    button_->setGeometry(8, kRowTop, width, kRowHeight);
    mirror_bones_->setGeometry(8 + width + 6, kRowTop, bones_width, kRowHeight);
    mirror_settings_->setGeometry(8 + width + 6 + bones_width, kRowTop, kSettingsWidth, kRowHeight);
    mirror_posing_->setGeometry(8 + width + 6 + bones_width + kSettingsWidth + 6, kRowTop, mirror_width, kRowHeight);
    return;
  }
  // At the row's right end: Mirror Posing, Mirror Bones, Setup Mode, then Bind.
  const int bind_width = bind_->fontMetrics().horizontalAdvance(bind_->text()) + 3 * padding;
  const bool bind = !bind_->isHidden();
  const int right = context_width - 8 - (bind ? bind_width + 6 : 0);
  if (bind) bind_->setGeometry(std::max(4, context_width - 8 - bind_width), kRowTop, bind_width, kRowHeight);
  const int x = std::max(4, right - (setup ? width : 0));
  button_->setGeometry(x, kRowTop, width, kRowHeight);
  const int bones_x = std::max(4, x - (setup ? 6 + kSettingsWidth + bones_width : 0));
  if (setup) {
    mirror_bones_->setGeometry(bones_x, kRowTop, bones_width, kRowHeight);
    mirror_settings_->setGeometry(bones_x + bones_width, kRowTop, kSettingsWidth, kRowHeight);
  }
  if (mirror) mirror_posing_->setGeometry(std::max(4, bones_x - (setup ? 6 : 0) - mirror_width), kRowTop, mirror_width, kRowHeight);
}

}  // namespace vecto_desktop
