#include "context_toolbar.hpp"
#include "../windows/attribute_help.hpp"

#include "alignment_control.hpp"
#include "bone_quick_actions.hpp"
#include "color_set_bar.hpp"
#include "transform_control.hpp"
#include "../windows/boolean_quick_actions.hpp"
#include "../windows/idle_prebuilder.hpp"
#include "../windows/menu_button.hpp"
#include "../windows/object_context_menu.hpp"
#include "../windows/pivot_quick_control.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/slice002_controls.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/mask_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QWidgetAction>

#include <algorithm>

namespace vecto_desktop {

using namespace vecto::ui::windows;

ContextToolbar::ContextToolbar(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()) {
  setObjectName(QStringLiteral("contextToolbar"));
  setAttribute(Qt::WA_StyledBackground, true);
}

void ContextToolbar::create_text_bar() {
  IdlePrebuilder::shared().enqueue(this, [this] { (void)text_bar(); });
}

Slice002Controls* ContextToolbar::text_bar() {
  if (text_bar_) return text_bar_;
  text_bar_ = new Slice002Controls(editor_, true,
      [this] { shell_.canvas().submit_scene(); sync_panels(); },
      [this] { shell_.canvas().submit_scene(); },
      [this](QString error) { shell_.show_warning(error); }, this);
  text_bar_->setObjectName(QStringLiteral("textContextToolbarControls"));
  // A child created under a shown toolbar stays hidden until shown.
  text_bar_->hide();
  place_text_bar();
  return text_bar_;
}

void ContextToolbar::place_text_bar() {
  if (text_bar_) text_bar_->setGeometry(216, 8, std::max(0, width() - 224), 48);
}

void ContextToolbar::set_text_bar_visible(bool visible) {
  if (visible) text_bar()->show();
  else if (text_bar_) text_bar_->hide();
}

void ContextToolbar::refresh_text_bar() {
  if (text_bar_) text_bar_->refresh();
}

void ContextToolbar::create_actions(AlignmentControl& alignment, TransformControl& transform, QWidget& snapping) {
  // Not under the canvas: children of the WA_PaintOnScreen canvas are native.
  context_actions_ = new QFrame(parentWidget());
  context_actions_->setObjectName(QStringLiteral("contextToolbarActions"));
  context_actions_->setAttribute(Qt::WA_StyledBackground, true);
  context_actions_->setProperty(kPopupsOpenUpward, true);
  // An 8 px inset on every side: 7 px inside the bar's 1 px border.
  auto* actions_row = new QHBoxLayout(context_actions_);
  actions_row->setContentsMargins(7, 7, 7, 7);
  actions_row->setSpacing(8);
  actions_row->addWidget(shell_.canvas().canvas_mode_control(), 0, Qt::AlignVCenter);
  actions_row->addWidget(shell_.canvas().canvas_channel_control(), 0, Qt::AlignVCenter);
  actions_row->addWidget(shell_.canvas().keep_children_control(), 0, Qt::AlignVCenter);
  bone_actions_ = new BoneQuickActions(shell_, context_actions_);
  actions_row->addWidget(bone_actions_, 0, Qt::AlignVCenter);
  actions_row->addSpacing(12);
  actions_row->addWidget(shell_.canvas().perspective_plane_control(), 0, Qt::AlignVCenter);
  // The Paint Brush's Color Sets take the free space on the left (docs/features/color-sets.md).
  color_set_bar_ = new ColorSetBar(shell_, context_actions_);
  color_set_bar_->hide();
  actions_row->addWidget(color_set_bar_, 0, Qt::AlignVCenter);
  actions_row->addStretch();

  create_mask_button_ = new QToolButton(context_actions_);
  create_mask_button_->setObjectName(QStringLiteral("CreateMaskButton"));
  vecto::ui::windows::bind_attribute_help(create_mask_button_, QStringLiteral("CreateMaskButton"), {}, QStringLiteral("Create Mask from Object"));
  create_mask_button_->setIcon(ui_icon(u"mask", {16, 16}));
  create_mask_button_->setIconSize({16, 16});
  create_mask_button_->setAccessibleName(QStringLiteral("Create Mask from Object"));
  create_mask_button_->setFixedSize(28, 28);
  connect(create_mask_button_, &QToolButton::clicked, this, [this] {
    const auto result = editor_.masks.create_from_selection();
    if (!result.ok) { shell_.show_warning(QString::fromStdString(result.message)); return; }
    shell_.canvas().submit_scene(); sync_panels();
  });
  actions_row->addWidget(create_mask_button_);
  // Convert, Booleans, Align, Transform and Pivot read as one segmented group:
  // no gaps, square inner corners and a shared 1 px divider.
  auto* dropdowns = new QHBoxLayout;
  dropdowns->setSpacing(0);
  actions_row->addLayout(dropdowns);

  convert_menu_button_ = new QToolButton(context_actions_);
  convert_menu_button_->setObjectName(QStringLiteral("ConvertMenuButton"));
  convert_menu_button_->setText(QStringLiteral("Convert"));
  convert_menu_button_->setAccessibleName(QStringLiteral("Convert"));
  bind_attribute_help(convert_menu_button_, QStringLiteral("ConvertMenuButton"), {}, QStringLiteral("Convert"));
  convert_menu_button_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  convert_menu_button_->setLayoutDirection(Qt::RightToLeft);
  convert_menu_button_->setIcon(ui_icon(u"chevron-down", {14, 14}));
  convert_menu_button_->setIconSize({14, 14});
  vecto::ui::windows::fit_dropdown_button(*convert_menu_button_);
  auto* convert_menu = new QMenu(convert_menu_button_);
  convert_menu->setObjectName(QStringLiteral("ConvertMenu"));
  connect(convert_menu_button_, &QToolButton::clicked, this, [this, convert_menu] {
    // Rebuilt per open: entries and their availability follow the current selection.
    convert_menu->clear();
    const auto changed = [this] { shell_.canvas().submit_scene(); sync_panels(); };
    populate_convert_menu(*convert_menu, editor_, changed,
        [this](QString error) { shell_.show_warning(error); }, &shell_.canvas());
    if (selection_convertible_to_curves(editor_))
      insert_convert_to_curves(*convert_menu, QStringLiteral("ConvertToCurvesQuickToolbarAction"),
          [this] { shell_.canvas().convert_selection_to_curves(); });
    convert_menu->ensurePolished();
    convert_menu->popup(right_aligned_popup_position(*convert_menu_button_, convert_menu->sizeHint()));
  });
  dropdowns->addWidget(convert_menu_button_);

  boolean_menu_button_ = new QToolButton(context_actions_);
  boolean_menu_button_->setObjectName(QStringLiteral("BooleanMenuButton"));
  vecto::ui::windows::bind_attribute_help(boolean_menu_button_, QStringLiteral("BooleanMenuButton"), {}, QStringLiteral("Booleans"));
  boolean_menu_button_->setText(QStringLiteral("Booleans"));
  boolean_menu_button_->setAccessibleName(QStringLiteral("Open Boolean operations"));
  boolean_menu_button_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  boolean_menu_button_->setLayoutDirection(Qt::RightToLeft);
  boolean_menu_button_->setIcon(ui_icon(u"chevron-down", {14, 14}));
  boolean_menu_button_->setIconSize({14, 14});
  vecto::ui::windows::fit_dropdown_button(*boolean_menu_button_);
  auto* boolean_menu = new QMenu(boolean_menu_button_);
  boolean_menu->setObjectName(QStringLiteral("BooleanMenu"));
  auto* boolean_action = new QWidgetAction(boolean_menu);
  boolean_quick_actions_ = new BooleanQuickActions(
      editor_, [this] { shell_.canvas().submit_scene(); },
      [this, boolean_menu] { boolean_menu->hide(); shell_.canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(std::move(error)); },
      boolean_menu);
  boolean_action->setDefaultWidget(boolean_quick_actions_);
  // QWidgetAction inherits explicit hiding from its default widget. The
  // selection-gated trigger owns availability; the popup action stays visible.
  boolean_action->setVisible(true);
  boolean_menu->addAction(boolean_action);
  connect(boolean_menu, &QMenu::aboutToHide, this,
          [this] { boolean_quick_actions_->cancelPreview(); });
  connect(boolean_menu_button_, &QToolButton::clicked, this, [this, boolean_menu] {
    boolean_quick_actions_->refresh();
    boolean_menu->ensurePolished();
    boolean_menu->popup(right_aligned_popup_position(*boolean_menu_button_, boolean_menu->sizeHint()));
  });
  dropdowns->addWidget(boolean_menu_button_);
  dropdowns->addWidget(&alignment);
  dropdowns->addWidget(&transform);
  alignment_control_ = &alignment;
  transform_control_ = &transform;
  pivot_control_ = new PivotQuickControl(editor_,
      [this] { shell_.canvas().submit_scene(); sync_panels(); },
      [this] { shell_.canvas().submit_scene(); shell_.canvas().update_overlays(); },
      [this](QString error) { shell_.show_warning(std::move(error)); },
      context_actions_);
  dropdowns->addWidget(pivot_control_);
  for (int index = 0; index < dropdowns->count(); ++index) {
    const char* segment = index == 0 ? "first" : index == dropdowns->count() - 1 ? "last" : "middle";
    dropdowns->itemAt(index)->widget()->setProperty("actionSegment", segment);
  }
  // Snapping ends the bar, apart from the dropdown group.
  actions_row->addWidget(&snapping);
  context_actions_->show();
}

void ContextToolbar::place_actions(const QRect& geometry) {
  if (context_actions_) context_actions_->setGeometry(geometry);
}

void ContextToolbar::sync_booleans() {
  if (!boolean_quick_actions_) return;
  create_mask_button_->setEnabled(vecto::ui::windows::selection_can_create_mask(editor_));
  const bool visual = !vecto::ui::windows::selected_visual_objects(editor_).empty();
  convert_menu_button_->setEnabled(visual);
  alignment_control_->setEnabled(visual);
  transform_control_->setEnabled(visual);
  boolean_quick_actions_->refresh();
  boolean_menu_button_->setEnabled(
      boolean_quick_actions_->previewActive() || editor_.creation.boolean_operation_eligible());
  bone_actions_->sync();
}

void ContextToolbar::set_color_sets_visible(bool visible) {
  if (color_set_bar_) color_set_bar_->setVisible(visible);
}

void ContextToolbar::sync_pivot() {
  if (pivot_control_) pivot_control_->refresh();
}

}  // namespace vecto_desktop
