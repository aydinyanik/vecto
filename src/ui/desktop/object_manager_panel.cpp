#include "../windows/attribute_help.hpp"
#include "../windows/application_settings.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "object_manager_panel.hpp"
#include "../windows/mask_source_sampler.hpp"

#include "creation_actions.hpp"
#include "../numeric_field.hpp"
#include "../windows/blend_mode_popup.hpp"
#include "../windows/component_animation_controls.hpp"
#include "../windows/hierarchy_tree.hpp"
#include "../windows/hierarchy_navigation.hpp"
#include "../windows/hierarchy_folding.hpp"
#include "../windows/mixed_value_widgets.hpp"
#include "../windows/object_context_menu.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/layer_3d_family.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "../windows/setup_package_navigation.hpp"

#include <QtCore/QSettings>
#include <QtGui/QAction>
#include <QtWidgets/QBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <utility>

namespace vecto_desktop {

using namespace vecto::ui::windows;

ObjectManagerPanel::ObjectManagerPanel(DesktopShell& shell, QWidget* parent)
    : QWidget(parent), shell_(shell), editor_(shell.editor()) {
  setObjectName(QStringLiteral("objectManagerPane"));
}

HierarchyTree* ObjectManagerPanel::create_tree() {
  tree_ = new HierarchyTree(editor_, [this] { shell_.canvas().submit_scene(); sync_panels(); },
                            [this](QString error) { shell_.show_warning(error); }, this);
  // Selected artboard rows are outlined on the canvas, ready to drag in the artboard grid.
  connect(tree_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          [this] { shell_.canvas().update_overlays(); });
  return tree_;
}

void ObjectManagerPanel::frame_selection() {
  if (!tree_) return;
  const auto& selection = editor_.session.selection();
  if (!selection.primary && !tree_->selectionModel()->isSelected(tree_->currentIndex())) return;
  // Reveal all selected objects, but frame the primary hierarchy.
  for (const auto& id : selection.ordered)
    for (auto parent = tree_->hierarchyModel().rowIndex(id).parent(); parent.isValid(); parent = parent.parent())
      tree_->setExpanded(parent, true);
  const auto row = selection.primary ? tree_->hierarchyModel().rowIndex(*selection.primary) : tree_->currentIndex();
  frame_hierarchy_row(*tree_, row);
}

void ObjectManagerPanel::follow_viewport_selection() {
  if (follow_selection_ && follow_selection_->isChecked()) frame_selection();
}

QPushButton* ObjectManagerPanel::create_settings_menu() {
  auto* button = new QPushButton(this);
  button->setObjectName(QStringLiteral("ObjectManagerSettings"));
  button->setFixedSize(30, 34);
  set_icon_button(button, u"menu", QStringLiteral("Object Manager settings"), {18, 18});
  auto* menu = new QMenu(button);
  menu->setObjectName(QStringLiteral("ObjectManagerSettingsMenu"));
  tree_->folding().addActions(*menu);
  menu->addSeparator();
  follow_selection_ = menu->addAction(QStringLiteral("Follow Selection"));
  follow_selection_->setObjectName(QStringLiteral("ObjectManagerFollowSelection"));
  follow_selection_->setCheckable(true);
  follow_selection_->setToolTip(QStringLiteral("Frame selections made in the viewport in the Object Manager"));
  follow_selection_->setChecked(application_settings().value("interface/objectManagerFollowSelection", true).toBool());
  connect(follow_selection_, &QAction::toggled, this, [](bool enabled) {
    application_settings().setValue("interface/objectManagerFollowSelection", enabled);
  });
  connect(button, &QPushButton::clicked, this, [button, menu] {
    menu->popup(button->mapToGlobal(QPoint(0, button->height())));
  });
  return button;
}

void ObjectManagerPanel::create_commands() {
  using Command = vecto::core::ActionResult (*)(vecto::core::EditorServices&);
  struct Entry final { const char* name; const char16_t* icon; const char* tooltip; Command run; };
  // The same commands as the Create menu and the object context menu. Paint Layer keeps the
  // modifier-key insertion modes; Parent to Null always wraps the selection.
  const std::array<Entry, 6> entries{{
      {"ObjectManagerNewPaintLayer", u"paintbrush",
       "Create New Paint Layer · Shift: child · Alt: parent · Ctrl: sibling",
       [](vecto::core::EditorServices& editor) { return editor.paint_layers.create_paint_layer(current_creation_mode()); }},
      {"ObjectManagerConvertToMask", u"mask", "Convert to Mask",
       [](vecto::core::EditorServices& editor) { return editor.masks.create_from_selection(); }},
      {"ObjectManagerAddMask", u"mask-plus", "Add Mask",
       [](vecto::core::EditorServices& editor) { return editor.masks.add_to_selection(); }},
      {"ObjectManagerParentToNull", u"folder-plus", "Parent to Null",
       [](vecto::core::EditorServices& editor) { return editor.creation.create_group(vecto::core::CreationMode::parent); }},
      {"ObjectManagerDuplicate", u"copy-plus", "Duplicate",
       [](vecto::core::EditorServices& editor) { return editor.hierarchy.duplicate_selection(); }},
      {"ObjectManagerCreateInstance", u"link", "Create Instance",
       [](vecto::core::EditorServices& editor) { return editor.creation.create_instance(); }},
  }};
  for (std::size_t index = 0; index < entries.size(); ++index) {
    const auto& entry = entries[index];
    auto* button = new QPushButton(this);
    button->setObjectName(QString::fromLatin1(entry.name));
    button->setFixedSize(30, 34);
    set_icon_button(button, QStringView(entry.icon), QString::fromUtf8(entry.tooltip), {18, 18});
    connect(button, &QPushButton::clicked, this, [this, run = entry.run, index] {
      auto result = shell_.canvas().finish_text_edit_for_external_action();
      if (result.ok) result = run(editor_);
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      shell_.canvas().submit_scene(); sync_panels();
      if (result.ok && index == 2) start_mask_source_sampler(editor_, this,
          [this] { shell_.canvas().submit_scene(); sync_panels(); },
          [this](QString message) { shell_.show_warning(message); });
    });
    if (index == 2 || index == 3 || index == 4) {
      bind_attribute_help(button, button->objectName());
      button->setToolTip(attribute_tooltip(button->objectName()));
    }
    commands_[index] = button;
  }
}

void ObjectManagerPanel::create_compositing() {
  create_commands();
// Object Manager Opacity and Blend Mode. Edits use the node property path, so
// animated tracks, Auto Key and field feedback follow the shared contract.
  object_blend_mode_ = new BlendModeButton(this);
  object_blend_mode_->setObjectName(QStringLiteral("ObjectManagerBlendMode"));
  object_opacity_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  object_opacity_->setObjectName(QStringLiteral("ObjectManagerOpacity"));
  object_opacity_->setAccessibleName(QStringLiteral("Object opacity percent"));
  object_opacity_->setFixedHeight(34);
  object_opacity_->setRange(0.0, 100.0);
  object_opacity_->setDecimals(1);
  object_opacity_->setSingleStep(1.0);
  object_opacity_->setDefaultValue(100.0);
  object_opacity_->setScrubStep(2.0);
  object_opacity_->setAbsoluteRangeScrub(true);
  object_opacity_->setFieldLabel(QStringLiteral("Opacity"));
  object_opacity_->setSuffix(QStringLiteral("%"));
  object_opacity_->setKeyboardTracking(true);
  object_opacity_->setToolTip(QStringLiteral(
      "Object opacity (0–100%); drag the field label to scrub"));
  // Each field finishes only the transaction it began, never a foreign one.
  const auto finish_owned = [this](bool& owned, bool commit) {
    if (!std::exchange(owned, false) || !editor_.session.transaction_active()) return;
    const auto result = commit ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
  };
  object_opacity_->setEditingCanceledCallback([this, finish_owned] {
    finish_owned(object_opacity_transaction_, false); shell_.canvas().submit_scene(); sync_panels();
  });
  const auto selected_objects = [this] {
    std::vector<vecto::core::Uuid> result;
    for (const auto& id : selected_visual_objects(editor_))
      if (editor_.session.document().object_of(id)) result.push_back(id);
    return result;
  };
  const auto key_changed = [this] { shell_.canvas().submit_scene(); sync_panels(); };
  const auto key_failed = [this](QString error) { shell_.show_warning(error); };
  object_opacity_key_ = authored_property_key(editor_, std::string(vecto::core::kNodeOpacity),
      key_changed, key_failed, object_opacity_, this);
  object_opacity_key_->setBeforeCommand([finish_owned, this] {
    finish_owned(object_opacity_transaction_, true);
  });
  object_blend_mode_key_ = authored_property_key(editor_, std::string(vecto::core::kNodeBlendMode),
      key_changed, key_failed, object_blend_mode_, this);
  const auto blend_edit = [](vecto::core::BlendMode mode) {
    return std::vector<vecto::core::PropertyEdit>{{std::string(vecto::core::kNodeBlendMode),
                                                   std::string(vecto::core::blend_mode_name(mode))}};
  };
  object_blend_mode_->setCallbacks(
      [this, selected_objects, finish_owned, blend_edit](vecto::core::BlendMode mode) {
        const auto ids = selected_objects();
        if (ids.empty()) return;
        if (!editor_.session.transaction_active()) {
          const auto began = editor_.session.begin_transaction("Preview Object Blend Mode");
          if (!began.ok) { shell_.show_warning(QString::fromStdString(began.message)); return; }
          object_blend_transaction_ = true;
        }
        const auto result = editor_.properties.stream_properties(blend_edit(mode));
        if (!result.ok) {
          finish_owned(object_blend_transaction_, false);
          show_status(QString::fromStdString(result.message));
        }
        shell_.canvas().submit_scene();
      },
      [this, finish_owned] { finish_owned(object_blend_transaction_, false); shell_.canvas().submit_scene(); },
      [this, blend_edit](vecto::core::BlendMode mode) {
        vecto::core::ActionResult result{true, {}};
        if (std::exchange(object_blend_transaction_, false) && editor_.session.transaction_active())
          result = editor_.session.commit_transaction();
        else result = editor_.properties.set_properties(blend_edit(mode), "Set Object Blend Mode");
        if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
        shell_.canvas().submit_scene(); sync_panels();
      });
  connect(object_opacity_, qOverload<double>(&QDoubleSpinBox::valueChanged),
          this, [this, selected_objects, finish_owned](double percent) {
    object_opacity_->setSpecialValueText({});
    object_opacity_->setProperty("vectoMixed", false);
    const auto ids = selected_objects();
    if (ids.empty()) return;
    if (!object_opacity_transaction_ || !editor_.session.transaction_active()) {
      const auto began = editor_.session.begin_transaction("Set Object Opacity");
      if (!began.ok) { shell_.show_warning(QString::fromStdString(began.message)); return; }
      object_opacity_transaction_ = true;
    }
    const auto result = editor_.properties.stream_properties(
        {{std::string(vecto::core::kNodeOpacity), percent / 100.0}});
    if (!result.ok) {
      finish_owned(object_opacity_transaction_, false);
      show_status(QString::fromStdString(result.message));
    }
    shell_.canvas().submit_scene();
  });
  const auto finish_opacity = [this, finish_owned] {
    finish_owned(object_opacity_transaction_, true);
    shell_.canvas().submit_scene(); sync_panels();
  };
  object_opacity_->setStepFinishedCallback(finish_opacity);
  connect(object_opacity_, &QDoubleSpinBox::editingFinished, this, finish_opacity);
}

void ObjectManagerPanel::create_lock() {
  object_lock_ = new QPushButton(this);
  object_lock_->setObjectName(QStringLiteral("ObjectManagerLock"));
  object_lock_->setCheckable(true);
  connect(object_lock_, &QPushButton::clicked, this, [this](bool locked) {
    auto result = shell_.canvas().finish_text_edit_for_external_action();
    if (result.ok) {
      // Edit locks only: each object keeps its Protect Alpha.
      vecto::core::LockScopes mask;
      mask.bits = vecto::core::kEditLockBits;
      vecto::core::LockScopes locks;
      locks.set(vecto::core::LockScope::full_branch, locked);
      result = editor_.hierarchy.set_target_locks(editor_.session.selection().ordered, mask, locks, "Set Locks");
    }
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    shell_.canvas().submit_scene(); sync_panels();
  });
  object_protect_alpha_ = new QPushButton(this);
  object_protect_alpha_->setObjectName(QStringLiteral("ObjectManagerProtectAlpha"));
  object_protect_alpha_->setCheckable(true);
  set_icon_button(object_protect_alpha_, u"protect-alpha", QString{}, {18, 18});
  object_protect_alpha_->setAccessibleName(QStringLiteral("Protect Alpha"));
  vecto::ui::windows::bind_attribute_help(object_protect_alpha_, QStringLiteral("PaintProtectAlpha"), {},
                                          QStringLiteral("Protect Alpha"));
  connect(object_protect_alpha_, &QPushButton::clicked, this, [this](bool enabled) {
    const auto targets = editor_.paint_layers.protect_alpha_targets(editor_.session.selection().ordered);
    const auto result = editor_.paint_layers.set_protect_alpha(targets, enabled);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    sync_panels();
  });
}

void ObjectManagerPanel::arrange() {
  auto* objects_layout = new QVBoxLayout(this);
  objects_layout->setContentsMargins(4, 4, 4, 4);
  objects_layout->setSpacing(4);
  auto* compositing = new QHBoxLayout;
  compositing->setSpacing(4);
  object_blend_mode_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  compositing->addWidget(object_blend_mode_, 1);
  object_opacity_->setFixedWidth(116);
  object_lock_->setFixedSize(34, 34);
  object_protect_alpha_->setFixedSize(34, 34);
  compositing->addWidget(object_opacity_);
  auto* commands = new QHBoxLayout;
  commands->setSpacing(2);
  for (auto* button : commands_) commands->addWidget(button);
  compositing->addLayout(commands);
  compositing->addWidget(object_protect_alpha_);
  compositing->addWidget(object_lock_);
  compositing->addWidget(create_settings_menu());
  objects_layout->addLayout(compositing);
  package_navigation_ = new SetupPackageNavigation(editor_, *tree_, this);
  package_navigation_->selection_changed = [this] { sync_panels(); };
  objects_layout->addWidget(package_navigation_);
  objects_layout->addWidget(tree_, 1);
}

void ObjectManagerPanel::edit_package_contents(const vecto::core::Uuid& owner) {
  if (package_navigation_) package_navigation_->enter(owner);
}

void ObjectManagerPanel::sync_selection_state() {
  if (package_navigation_) package_navigation_->refresh();
  const bool has_selection = !editor_.session.selection().ordered.empty();
  const bool all_locked = has_selection && std::ranges::all_of(
      editor_.session.selection().ordered, [&](const auto& id) {
        return editor_.session.document().locks_of(id).value_or(vecto::core::LockScopes{}).edit_locked();
      });
  object_lock_->setEnabled(has_selection);
  commands_[1]->setEnabled(selection_can_create_mask(editor_));
  const auto effect = editor_.session.selected_effect();
  commands_[2]->setEnabled(std::ranges::any_of(editor_.session.selection().ordered, [&](const auto& owner) {
    return editor_.masks.can_add(owner, effect ? std::optional{effect->effect} : std::nullopt);
  }));
  for (auto* button : {commands_[3], commands_[4], commands_[5]}) button->setEnabled(has_selection);
  object_lock_->setChecked(all_locked);
  set_icon_button(object_lock_, all_locked ? u"lock" : u"lock-open",
                  all_locked ? QStringLiteral("Unlock selected items")
                             : QStringLiteral("Lock selected items"), {18, 18});
  // Enabled only for Paint Layers and Drawing Layers (shapes and other objects have no
  // pixels to protect); checked when all of them protect alpha.
  const auto alpha_targets = editor_.paint_layers.protect_alpha_targets(editor_.session.selection().ordered);
  object_protect_alpha_->setEnabled(!alpha_targets.empty());
  object_protect_alpha_->setChecked(!alpha_targets.empty() && std::ranges::all_of(alpha_targets, [&](const auto& id) {
    return editor_.session.document().paint_alpha_protected(id);
  }));
  std::vector<const vecto::core::VectoObjectIntent*> compositing_objects;
  // Sampled values keep animated Opacity/Blend Mode fields in sync with time.
  for (const auto& id : selected_visual_objects(editor_))
    if (const auto* object = editor_.session.displayed_document().object_of(id);
        object && !editor_.session.document().motion_tracking.find(id)) // trackers do not composite
      compositing_objects.push_back(object);
  const bool has_compositing = !compositing_objects.empty();
  object_blend_mode_->setEnabled(has_compositing);
  object_opacity_->setEnabled(has_compositing);
  if (has_compositing) {
    const auto blend = compositing_objects.front()->blend_mode;
    const double opacity = compositing_objects.front()->opacity;
    const bool blend_mixed = std::ranges::any_of(compositing_objects,
        [&](const auto* object) { return object->blend_mode != blend; });
    const bool opacity_mixed = std::ranges::any_of(compositing_objects,
        [&](const auto* object) { return object->opacity != opacity; });
    object_blend_mode_->setMode(blend, blend_mixed);
    object_blend_mode_->setAllowPassThrough(std::ranges::all_of(
        editor_.session.selection().ordered, [&](const auto& id) {
          return vecto::core::supports_object_blend_mode(
              editor_.session.document(), id, vecto::core::BlendMode::pass_through);
        }));
    set_numeric_mixed(*object_opacity_, opacity_mixed, opacity * 100.0);
  } else {
    object_blend_mode_->setMode(vecto::core::BlendMode::normal, false);
    object_blend_mode_->setAllowPassThrough(false);
    set_numeric_mixed(*object_opacity_, false, 100.0);
  }
  object_opacity_key_->refresh();
  object_blend_mode_key_->refresh();
}

}  // namespace vecto_desktop
