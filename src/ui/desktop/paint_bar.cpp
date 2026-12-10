#include "../windows/inspector_refresh.hpp"
#include "paint_bar.hpp"
#include "paint_ink_color.hpp"

#include "rig_bone_tree_delegate.hpp"
#include "../system_cursor.hpp"
#include "../numeric_field.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/object_context_menu.hpp"
#include "../windows/compact_appearance_color_control.hpp"
#include "../windows/paint_color_sets.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/rig_weight_overlay.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QPixmap>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto_desktop {

using namespace vecto::ui::windows;
using vecto::ui::system_cursor;

namespace {
// Between the bar's groups of controls, on top of the row's spacing.
constexpr int kBarGroupGap = 8;
}  // namespace

PaintBar::PaintBar(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()), canvas_(&shell.canvas()) {
  // Paint quick settings. On a Paint Layer the bar is the active Paint tool's own; a Paint
  // Field or Bone Weights keeps it with the selection, where the Paint toggle enters and
  // leaves the canvas brush.
  setObjectName(QStringLiteral("PaintFieldToolContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(system_cursor(Qt::ArrowCursor));
  hide();
  auto* paint_row = new QHBoxLayout(this);
  paint_row->setContentsMargins(8, 2, 8, 2);
  paint_row->setSpacing(4);
  paint_field_title_ = new QLabel(QStringLiteral("Paint Field"), this);
  paint_row->addWidget(paint_field_title_);
  paint_field_toggle_ = new QPushButton(QStringLiteral("Paint"), this);
  paint_field_toggle_->setObjectName(QStringLiteral("PaintFieldQuickPaint"));
  paint_field_toggle_->setCheckable(true);
  paint_field_toggle_->setIcon(ui_icon(u"paintbrush", {16, 16}));
  paint_field_toggle_->setToolTip(QStringLiteral("Paint on the canvas · Shift straight line · Ctrl+Shift Blur · Ctrl subtract · Alt-drag radius · Esc exits"));
  paint_row->addWidget(paint_field_toggle_);
  connect(paint_field_toggle_, &QPushButton::clicked, this, [this](bool checked) {
    if (checked) canvas_->activate_paint_field_tool();
    else canvas_->activate_move_tool();
    canvas_->setFocus(Qt::ShortcutFocusReason);
    sync_panels();
  });
  paint_field_mode_ = new QComboBox(this);
  paint_field_mode_->setObjectName(QStringLiteral("PaintFieldQuickMode"));
  paint_field_mode_->setAccessibleName(QStringLiteral("Paint Field brush mode"));
  for (const auto* label : kPaintFieldBrushModeLabels) paint_field_mode_->addItem(QString::fromLatin1(label));
  paint_row->addWidget(paint_field_mode_);
  // Paint Layers have their own modes: ink, and effects that rework the pixels.
  paint_layer_mode_ = new QComboBox(this);
  paint_layer_mode_->setObjectName(QStringLiteral("PaintLayerQuickMode"));
  paint_layer_mode_->setAccessibleName(QStringLiteral("Paint Layer brush mode"));
  paint_layer_mode_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);  // A tight bar never cuts the mode's name.
  vecto::ui::windows::bind_attribute_help(paint_layer_mode_, QStringLiteral("PaintLayerBrushMode"));
  for (const auto* label : kPaintLayerModeLabels) paint_layer_mode_->addItem(QString::fromLatin1(label));
  paint_layer_mode_->hide();
  paint_row->addWidget(paint_layer_mode_);
  paint_layer_protect_alpha_ = new QPushButton(this);
  paint_layer_protect_alpha_->setObjectName(QStringLiteral("PaintLayerQuickProtectAlpha"));
  paint_layer_protect_alpha_->setCheckable(true);
  paint_layer_protect_alpha_->setFocusPolicy(Qt::NoFocus);  // The keys stay on the canvas.
  set_icon_button(paint_layer_protect_alpha_, u"protect-alpha", QString{}, {16, 16});
  paint_layer_protect_alpha_->setAccessibleName(QStringLiteral("Protect Alpha"));
  bind_attribute_help(paint_layer_protect_alpha_, QStringLiteral("PaintProtectAlpha"), {}, QStringLiteral("Protect Alpha"));
  paint_layer_protect_alpha_->hide();
  connect(paint_layer_protect_alpha_, &QPushButton::clicked, this, [this](bool enabled) {
    const auto targets = editor_.paint_layers.protect_alpha_targets(editor_.session.selection().ordered);
    const auto result = editor_.paint_layers.set_protect_alpha(targets, enabled);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    sync_panels();
  });
  connect(paint_layer_mode_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.layer_mode = static_cast<vecto::core::PaintStrokeMode>(index);
    set_paint_field_brush(brush);
  });
  connect(paint_field_mode_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.mode = static_cast<vecto::core::PaintFieldBrushMode>(index);
    set_paint_field_brush(brush);
  });
  const auto paint_quick_field = [this, paint_row](QString name, QString label, double minimum,
                                                   double maximum, double step, double scale,
                                                   double PaintFieldBrush::*member, QString suffix) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(this);
    field->setObjectName(std::move(name));
    field->setAccessibleName(QStringLiteral("Paint Field brush ") + label.toLower());
    field->setFieldLabel(std::move(label));
    field->setRange(minimum, maximum);
    field->setDefaultValue(PaintFieldBrush{}.*member * scale);
    field->setValue(paint_field_brush().*member * scale);
    field->setSingleStep(step);
    field->setScrubStep(step * 0.25);
    field->setDecimals(1);
    field->setSuffix(std::move(suffix));
    field->setMinimumWidth(104);
    paint_row->addWidget(field);
    connect(field, &QDoubleSpinBox::valueChanged, this, [member, scale](double value) {
      auto brush = paint_field_brush();
      brush.*member = value / scale;
      set_paint_field_brush(brush);
    });
    paint_field_quick_fields_.push_back({field, member, scale});
  };
  // A pencil toggle right after the value that pen pressure varies. The theme's checked
  // icon button state shows it on, and its help names what it drives.
  const auto paint_pressure = [this, paint_row](QString name, QString accessible_name, bool PaintFieldBrush::*member) {
    auto* button = new QPushButton(this);
    button->setObjectName(name);
    button->setCheckable(true);
    button->setFocusPolicy(Qt::NoFocus);  // The keys stay on the canvas: Space still pans after a click.
    set_icon_button(button, u"pencil", attribute_tooltip(name), {16, 16});
    button->setAccessibleName(std::move(accessible_name));
    bind_attribute_help(button, name);
    button->setChecked(paint_field_brush().*member);
    paint_row->addWidget(button);
    connect(button, &QPushButton::clicked, this, [member](bool checked) {
      auto brush = paint_field_brush();
      brush.*member = checked;
      set_paint_field_brush(brush);
    });
    paint_field_pressure_buttons_.push_back({button, member});
  };
  paint_quick_field(QStringLiteral("PaintFieldQuickRadius"), QStringLiteral("Radius"), 0.5, 10'000.0, 1.0, 1.0,
                    &PaintFieldBrush::radius, {});
  paint_pressure(QStringLiteral("PaintFieldQuickPressureSize"), QStringLiteral("Pen pressure controls Radius"),
                 &PaintFieldBrush::pressure_size);
  paint_quick_field(QStringLiteral("PaintFieldQuickHardness"), QStringLiteral("Hardness"), 0.0, 100.0, 1.0, 100.0,
                    &PaintFieldBrush::hardness, QStringLiteral("%"));
  paint_quick_field(QStringLiteral("PaintFieldQuickStrength"), QStringLiteral("Strength"), 0.0, 100.0, 1.0, 100.0,
                    &PaintFieldBrush::strength, QStringLiteral("%"));
  paint_pressure(QStringLiteral("PaintFieldQuickPressureStrength"), QStringLiteral("Pen pressure controls Strength"),
                 &PaintFieldBrush::pressure_strength);
  paint_quick_field(QStringLiteral("PaintFieldQuickFlow"), QStringLiteral("Flow"), 1.0, 100.0, 1.0, 100.0,
                    &PaintFieldBrush::flow, QStringLiteral("%"));
  paint_quick_field(QStringLiteral("PaintLayerQuickBlurSize"), QStringLiteral("Blur Size"), 0.1, 1000.0, 1.0, 1.0,
                    &PaintFieldBrush::blur_size, {});
  paint_layer_blur_size_ = paint_field_quick_fields_.back().field;
  paint_layer_blur_size_->setToolTip(QStringLiteral("How far Blur and Sharpen reach, in document units, independent of the brush size"));
  paint_layer_blur_size_->hide();
  paint_layer_liquify_ = new QComboBox(this);
  paint_layer_liquify_->setObjectName(QStringLiteral("PaintLayerQuickLiquifyTool"));
  paint_layer_liquify_->setAccessibleName(QStringLiteral("Liquify tool"));
  paint_layer_liquify_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  vecto::ui::windows::bind_attribute_help(paint_layer_liquify_, QStringLiteral("PaintLiquifyTool"));
  for (const auto* label : kPaintLiquifyToolLabels) paint_layer_liquify_->addItem(QString::fromLatin1(label));
  paint_layer_liquify_->hide();
  paint_row->addWidget(paint_layer_liquify_);
  connect(paint_layer_liquify_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.liquify_tool = static_cast<vecto::core::PaintLiquifyTool>(index);
    set_paint_field_brush(brush);
  });
  for (bool take : {true, false}) {
    auto* button = new QPushButton(take ? QStringLiteral("Snapshot") : QStringLiteral("Clear"), this);
    button->setObjectName(take ? QStringLiteral("PaintLiquifySnapshot") : QStringLiteral("PaintLiquifySnapshotClear"));
    button->setAccessibleName(take ? QStringLiteral("Snapshot") : QStringLiteral("Clear Snapshot"));
    vecto::ui::windows::bind_attribute_help(button, button->objectName());
    button->hide();
    paint_row->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, take] {
      if (take) canvas_->take_liquify_snapshot();
      else canvas_->clear_liquify_snapshot();
    });
    (take ? paint_layer_snapshot_ : paint_layer_snapshot_clear_) = button;
  }
  paint_layer_range_ = new QComboBox(this);
  paint_layer_range_->setObjectName(QStringLiteral("PaintLayerQuickRange"));
  paint_layer_range_->setAccessibleName(QStringLiteral("Dodge and Burn range"));
  paint_layer_range_->setToolTip(QStringLiteral("Which tones Dodge and Burn change most"));
  for (const auto* label : {"Shadows", "Midtones", "Highlights"}) paint_layer_range_->addItem(QString::fromLatin1(label));
  paint_layer_range_->hide();
  paint_row->addWidget(paint_layer_range_);
  connect(paint_layer_range_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.tonal_range = static_cast<vecto::core::PaintTonalRange>(index);
    set_paint_field_brush(brush);
  });
  paint_layer_build_up_ = new QComboBox(this);
  paint_layer_build_up_->setObjectName(QStringLiteral("PaintLayerQuickBuildUp"));
  paint_layer_build_up_->setAccessibleName(QStringLiteral("Dodge and Burn build up"));
  paint_layer_build_up_->addItem(QStringLiteral("Builds Up"));
  paint_layer_build_up_->setItemData(0, QStringLiteral("Scrubbing over the same spot in one stroke keeps lightening or darkening"),
                                     Qt::ToolTipRole);
  paint_layer_build_up_->addItem(QStringLiteral("One Pass per Stroke"));
  paint_layer_build_up_->setItemData(1, QStringLiteral("One stroke never goes past its Exposure, however often you scrub; lift the pen to add more"),
                                     Qt::ToolTipRole);
  paint_layer_build_up_->setToolTip(QStringLiteral("Whether scrubbing within one stroke keeps adding to Dodge and Burn"));
  paint_layer_build_up_->hide();
  paint_row->addWidget(paint_layer_build_up_);
  connect(paint_layer_build_up_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.build_up = index == 0;
    set_paint_field_brush(brush);
  });
  paint_row->addSpacing(kBarGroupGap);
  paint_field_overlay_ = new QComboBox(this);
  paint_field_overlay_->setObjectName(QStringLiteral("PaintFieldQuickOverlay"));
  paint_field_overlay_->setAccessibleName(QStringLiteral("Paint Field overlay color"));
  paint_field_overlay_->setToolTip(QStringLiteral("Viewport color for the selected Paint Field's values"));
  for (const auto& [name, color] : kPaintFieldOverlayColors) {
    QPixmap swatch(12, 12); swatch.fill(QColor::fromRgb(color));
    paint_field_overlay_->addItem(QIcon(swatch), QString::fromLatin1(name));
  }
  paint_row->addWidget(paint_field_overlay_);
  paint_layer_color_ = make_paint_ink_color_control(editor_, QStringLiteral("Ink"), this);
  paint_layer_color_->setObjectName(QStringLiteral("PaintLayerQuickColor"));
  paint_layer_color_->setAccessibleName(QStringLiteral("Paint Layer ink color"));
  paint_layer_color_->hide();
  paint_row->addWidget(paint_layer_color_);
  // Pixel art: whole-pixel sizes and hard edges. A tool preference like the ink.
  paint_layer_aliased_ = new QCheckBox(QStringLiteral("Aliased"), this);
  paint_layer_aliased_->setObjectName(QStringLiteral("PaintLayerQuickAliased"));
  paint_layer_aliased_->setToolTip(QStringLiteral("Pixel art: whole-pixel brush sizes and hard pixel edges"));
  paint_layer_aliased_->setChecked(paint_field_brush().aliased);
  paint_layer_aliased_->hide();
  paint_row->addWidget(paint_layer_aliased_);
  connect(paint_layer_aliased_, &QCheckBox::toggled, this, [](bool checked) {
    auto brush = paint_field_brush();
    brush.aliased = checked;
    set_paint_field_brush(brush);
  });
  paint_field_quick_checks_.push_back({paint_layer_aliased_, &PaintFieldBrush::aliased});
  // Sampling tools read the layer over what is drawn below it; they still
  // write to the selected layer only. A tool preference like the ink.
  paint_layer_sample_all_ = new QCheckBox(QStringLiteral("Sample All Layers"), this);
  paint_layer_sample_all_->setObjectName(QStringLiteral("PaintLayerQuickSampleAll"));
  vecto::ui::windows::bind_attribute_help(paint_layer_sample_all_, QStringLiteral("PaintSampleAllLayers"));
  paint_layer_sample_all_->setChecked(paint_field_brush().sample_all_layers);
  paint_layer_sample_all_->hide();
  paint_row->addWidget(paint_layer_sample_all_);
  connect(paint_layer_sample_all_, &QCheckBox::toggled, this, [](bool checked) {
    auto brush = paint_field_brush();
    brush.sample_all_layers = checked;
    set_paint_field_brush(brush);
  });
  paint_field_quick_checks_.push_back({paint_layer_sample_all_, &PaintFieldBrush::sample_all_layers});
  paint_layer_clone_aligned_ = new QCheckBox(QStringLiteral("Aligned"), this);
  paint_layer_clone_aligned_->setObjectName(QStringLiteral("PaintCloneAligned"));
  vecto::ui::windows::bind_attribute_help(paint_layer_clone_aligned_, QStringLiteral("PaintCloneAligned"));
  paint_layer_clone_aligned_->setChecked(paint_field_brush().clone_aligned);
  paint_layer_clone_aligned_->hide();
  paint_row->addWidget(paint_layer_clone_aligned_);
  connect(paint_layer_clone_aligned_, &QCheckBox::toggled, this, [](bool checked) {
    auto brush = paint_field_brush();
    brush.clone_aligned = checked;
    set_paint_field_brush(brush);
  });
  paint_field_quick_checks_.push_back({paint_layer_clone_aligned_, &PaintFieldBrush::clone_aligned});
  paint_quick_field(QStringLiteral("PaintCloneOverlay"), QStringLiteral("Overlay"), 0.0, 100.0, 1.0, 100.0,
                    &PaintFieldBrush::clone_overlay, QStringLiteral("%"));
  paint_layer_clone_overlay_ = paint_field_quick_fields_.back().field;
  vecto::ui::windows::bind_attribute_help(paint_layer_clone_overlay_, QStringLiteral("PaintCloneOverlay"));
  paint_layer_clone_overlay_->hide();
  paint_layer_heal_type_ = new QComboBox(this);
  paint_layer_heal_type_->setObjectName(QStringLiteral("PaintHealType"));
  paint_layer_heal_type_->setAccessibleName(QStringLiteral("Spot Healing type"));
  paint_layer_heal_type_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  vecto::ui::windows::bind_attribute_help(paint_layer_heal_type_, QStringLiteral("PaintHealType"));
  for (const auto* label : kPaintHealTypeLabels) paint_layer_heal_type_->addItem(QString::fromLatin1(label));
  paint_layer_heal_type_->hide();
  paint_row->addWidget(paint_layer_heal_type_);
  connect(paint_layer_heal_type_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.heal_type = static_cast<vecto::core::PaintHealType>(index);
    set_paint_field_brush(brush);
  });
  paint_layer_heal_blend_ = new QComboBox(this);
  paint_layer_heal_blend_->setObjectName(QStringLiteral("PaintHealBlend"));
  paint_layer_heal_blend_->setAccessibleName(QStringLiteral("Spot Healing blend"));
  paint_layer_heal_blend_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
  vecto::ui::windows::bind_attribute_help(paint_layer_heal_blend_, QStringLiteral("PaintHealBlend"));
  for (const auto* label : kPaintHealBlendLabels) paint_layer_heal_blend_->addItem(QString::fromLatin1(label));
  paint_layer_heal_blend_->hide();
  paint_row->addWidget(paint_layer_heal_blend_);
  connect(paint_layer_heal_blend_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.heal_blend = static_cast<vecto::core::PaintHealBlend>(index);
    set_paint_field_brush(brush);
  });
  paint_quick_field(QStringLiteral("PaintHealDiffusion"), QStringLiteral("Diffusion"),
                    double(vecto::core::kPaintHealDiffusionMinimum), double(vecto::core::kPaintHealDiffusionMaximum), 1.0, 1.0,
                    &PaintFieldBrush::heal_diffusion, QString{});
  paint_layer_heal_diffusion_ = paint_field_quick_fields_.back().field;
  paint_layer_heal_diffusion_->setDecimals(0);
  vecto::ui::windows::bind_attribute_help(paint_layer_heal_diffusion_, QStringLiteral("PaintHealDiffusion"));
  paint_layer_heal_diffusion_->hide();
  paint_layer_heal_again_ = new QPushButton(QStringLiteral("Try Another"), this);
  paint_layer_heal_again_->setObjectName(QStringLiteral("PaintHealTryAnother"));
  paint_layer_heal_again_->setAccessibleName(QStringLiteral("Try another healing result"));
  vecto::ui::windows::bind_attribute_help(paint_layer_heal_again_, QStringLiteral("PaintHealTryAnother"));
  paint_layer_heal_again_->hide();
  paint_row->addWidget(paint_layer_heal_again_);
  connect(paint_layer_heal_again_, &QPushButton::clicked, this, [this] { canvas_->try_another_heal(); });
  // A cel under a Rig Binding shows its rest pose while painted unless this is on.
  paint_layer_through_pose_ = new QCheckBox(QStringLiteral("Paint Through Pose"), this);
  paint_layer_through_pose_->setObjectName(QStringLiteral("PaintLayerQuickThroughPose"));
  paint_layer_through_pose_->setToolTip(QStringLiteral(
      "Paint the bound cel as posed; strokes map back to its rest pixels. Off shows the cel in its rest pose while you paint"));
  paint_layer_through_pose_->setChecked(paint_field_brush().paint_through_pose);
  paint_layer_through_pose_->hide();
  paint_row->addWidget(paint_layer_through_pose_);
  connect(paint_layer_through_pose_, &QCheckBox::toggled, this, [](bool checked) {
    auto brush = paint_field_brush();
    brush.paint_through_pose = checked;
    set_paint_field_brush(brush);
  });
  paint_field_quick_checks_.push_back({paint_layer_through_pose_, &PaintFieldBrush::paint_through_pose});
  // Drawings with Lines and Color sublayers: the brush and eraser work on the
  // line art, the color, or both, without reselecting rows.
  paint_layer_paint_on_ = new QComboBox(this);
  paint_layer_paint_on_->setObjectName(QStringLiteral("PaintLayerQuickPaintOn"));
  paint_layer_paint_on_->setAccessibleName(QStringLiteral("Paint On"));
  paint_layer_paint_on_->addItems({QStringLiteral("Selected Layer"), QStringLiteral("Lines"), QStringLiteral("Areas"),
                                   QStringLiteral("Lines & Areas")});
  paint_layer_paint_on_->setToolTip(QStringLiteral(
      "Which sublayer of the drawing the brush and eraser work on · Lines & Areas erases line art and color together"));
  paint_layer_paint_on_->setCurrentIndex(static_cast<int>(paint_field_brush().paint_on));
  paint_layer_paint_on_->hide();
  paint_row->addWidget(paint_layer_paint_on_);
  connect(paint_layer_paint_on_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.paint_on = static_cast<PaintOn>(std::clamp(index, 0, 3));
    set_paint_field_brush(brush);
  });
  connect(paint_field_overlay_, &QComboBox::activated, this, [](int index) {
    paint_field_overlay_color() = static_cast<std::size_t>(std::max(0, index));
    if (paint_field_brush_changed()) paint_field_brush_changed()();
  });
  build_weight_controls(paint_row);
  // Spare width stays before the last control: controls keep their sizes and their
  // groups stay close, and the layer's Protect Alpha sits at the far right.
  paint_row->addStretch(1);
  paint_row->addWidget(paint_layer_protect_alpha_);
}

namespace {
// The closed Bone box around its name: padding, swatch, gap and arrow.
constexpr int kWeightBoneBoxChrome = 60;
// Longer names elide in the closed box; the popup still shows them whole.
constexpr int kWeightBoneBoxLongestName = 120;
// The part box when the bar is short of room.
constexpr int kWeightNarrowBoxWidth = 64;
}  // namespace

void PaintBar::build_weight_controls(QHBoxLayout* row) {
  using Mode = vecto::core::PaintFieldBrushMode;
  static constexpr std::array<std::pair<const char*, Mode>, 3> kModes{
      {{"Add", Mode::paint}, {"Subtract", Mode::erase}, {"Smooth", Mode::blur}}};
  auto at = row->indexOf(paint_field_mode_) + 1;
  weight_mode_ = new QComboBox(this);
  weight_mode_->setObjectName(QStringLiteral("RigWeightQuickMode"));
  weight_mode_->setAccessibleName(QStringLiteral("Bone weight brush mode"));
  weight_mode_->setToolTip(QStringLiteral(
      "Add raises the picked Bone's weight and Subtract lowers it; the other Bones share the rest. Smooth evens out every "
      "Bone's weight · Ctrl+Shift Smooth · Ctrl Subtract · Shift straight line"));
  for (const auto& [label, mode] : kModes) weight_mode_->addItem(QString::fromLatin1(label));
  weight_mode_->hide();
  row->insertWidget(at++, weight_mode_);
  connect(weight_mode_, &QComboBox::activated, this, [](int index) {
    auto brush = paint_field_brush();
    brush.mode = kModes[static_cast<std::size_t>(std::clamp(index, 0, 2))].second;
    set_paint_field_brush(brush);
  });
  weight_bone_ = new QComboBox(this);
  weight_bone_->setObjectName(QStringLiteral("RigWeightQuickBone"));
  weight_bone_->setAccessibleName(QStringLiteral("Painted Bone"));
  bind_attribute_help(weight_bone_, QStringLiteral("bone.weight_painted_bone"));
  weight_bone_->setItemDelegate(new RigBoneTreeDelegate(weight_bone_));
  weight_bone_->hide();
  row->insertWidget(at++, weight_bone_);
  connect(weight_bone_, &QComboBox::activated, this, [this](int index) {
    canvas_->set_rig_weight_bone(weight_bone_->itemData(index, RigBoneTreeDelegate::kBoneRole).value<qulonglong>());
  });
  weight_part_ = new QComboBox(this);
  weight_part_->setObjectName(QStringLiteral("RigWeightQuickPart"));
  weight_part_->setAccessibleName(QStringLiteral("Weighted part"));
  weight_part_->setToolTip(QStringLiteral("The part Assign and Reset Part change; a stroke picks the part it starts on"));
  // In a narrow bar this gives way first: the Bone is the one painted with.
  weight_part_->setMinimumWidth(kWeightNarrowBoxWidth);
  weight_part_->hide();
  row->insertWidget(at++, weight_part_);
  connect(weight_part_, &QComboBox::activated, this, [this](int index) {
    if (index >= 0 && std::size_t(index) < weight_parts_.size()) canvas_->set_rig_weight_part(weight_parts_[std::size_t(index)]);
  });
  weight_mirror_ = new QPushButton(QStringLiteral("Mirror"), this);
  weight_mirror_->setObjectName(QStringLiteral("RigWeightQuickMirror"));
  weight_mirror_->setAccessibleName(QStringLiteral("Mirror weight strokes"));
  weight_mirror_->setCheckable(true);
  bind_attribute_help(weight_mirror_, QStringLiteral("bone.weight_mirror"));
  weight_mirror_->hide();
  row->insertWidget(at++, weight_mirror_);
  connect(weight_mirror_, &QPushButton::toggled, this, [](bool checked) {
    rig_weight_mirror_enabled() = checked;
    if (paint_field_brush_changed()) paint_field_brush_changed()();
  });
  weight_menu_button_ = new QToolButton(this);
  weight_menu_button_->setObjectName(QStringLiteral("RigWeightQuickMenu"));
  weight_menu_button_->setText(QStringLiteral("Weights"));
  weight_menu_button_->setAccessibleName(QStringLiteral("Weight commands"));
  bind_attribute_help(weight_menu_button_, QStringLiteral("bone.weight_commands"));
  weight_menu_button_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  weight_menu_button_->setLayoutDirection(Qt::RightToLeft);
  weight_menu_button_->setIcon(ui_icon(u"chevron-down", {14, 14}));
  weight_menu_button_->setIconSize({14, 14});
  fit_dropdown_button(*weight_menu_button_);
  weight_menu_ = new QMenu(weight_menu_button_);
  weight_menu_->setObjectName(QStringLiteral("RigWeightMenu"));
  weight_menu_->setToolTipsVisible(true);
  weight_menu_button_->hide();
  row->addSpacing(kBarGroupGap);
  row->addWidget(weight_menu_button_);
  connect(weight_menu_button_, &QToolButton::clicked, this, [this] { show_weight_menu(); });
  weight_overlay_opacity_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  weight_overlay_opacity_->setObjectName(QStringLiteral("RigWeightQuickOverlayOpacity"));
  weight_overlay_opacity_->setAccessibleName(QStringLiteral("Weight overlay opacity"));
  weight_overlay_opacity_->setFieldLabel(QStringLiteral("Overlay"));
  weight_overlay_opacity_->setRange(0.0, 100.0);
  weight_overlay_opacity_->setDefaultValue(kRigWeightOverlayDefaultOpacity * 100.0);
  weight_overlay_opacity_->setValue(rig_weight_overlay_opacity() * 100.0);
  weight_overlay_opacity_->setSingleStep(1.0);
  weight_overlay_opacity_->setScrubStep(0.25);
  weight_overlay_opacity_->setDecimals(1);
  weight_overlay_opacity_->setSuffix(QStringLiteral("%"));
  weight_overlay_opacity_->setMinimumWidth(104);
  bind_attribute_help(weight_overlay_opacity_, QStringLiteral("bone.weight_overlay_opacity"));
  weight_overlay_opacity_->hide();
  row->addWidget(weight_overlay_opacity_);
  connect(weight_overlay_opacity_, &QDoubleSpinBox::valueChanged, this, [](double value) {
    rig_weight_overlay_opacity() = value / 100.0;
    if (paint_field_brush_changed()) paint_field_brush_changed()();
  });
}

void PaintBar::show_weight_menu() {
  const auto target = canvas_->rig_weight_target();
  if (!target) return;
  // Rebuilt per open: the entries follow the part and its Point Selections.
  weight_menu_->clear();
  const auto add = [this](const QString& label, const QString& help, bool enabled, auto action) {
    auto* entry = weight_menu_->addAction(label);
    entry->setToolTip(attribute_tooltip(help));
    entry->setEnabled(enabled);
    connect(entry, &QAction::triggered, this, action);
  };
  const bool part = target->part.has_value();
  const auto assign_help = QStringLiteral("bone.weight_assign");
  add(QStringLiteral("Assign to Whole Part"), assign_help, part, [this] { assign_weights(std::nullopt); });
  const auto& doc = editor_.session.document();
  if (const auto* path = part ? doc.find_path(*target->part) : nullptr)
    for (const auto& tag : path->point_selection_tags) {
      const auto id = tag.id;
      add(QStringLiteral("Assign to %1").arg(QString::fromStdString(tag.name)), assign_help, true,
          [this, id] { assign_weights(id); });
    }
  add(QStringLiteral("Reset Part"), QStringLiteral("bone.weight_reset_part"), part, [this] {
    const auto now = canvas_->rig_weight_target();
    if (!now || !now->part) return;
    const auto result = editor_.drawing_layers.reset_rig_weights(std::pair{now->binding, *now->part});
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    sync_panels();
  });
  weight_menu_->addSeparator();
  const auto mirror = [this](bool to_right) {
    const auto result = editor_.drawing_layers.mirror_rig_weights(to_right);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    canvas_->submit_scene();
    sync_panels();
  };
  const auto mirror_help = QStringLiteral("bone.weight_mirror_weights");
  add(QStringLiteral("Mirror Weights Left to Right"), mirror_help, true, [mirror] { mirror(true); });
  add(QStringLiteral("Mirror Weights Right to Left"), mirror_help, true, [mirror] { mirror(false); });
  weight_menu_->ensurePolished();
  const auto below_right = weight_menu_button_->mapToGlobal(QPoint(weight_menu_button_->width(), weight_menu_button_->height() + 2));
  weight_menu_->popup(below_right - QPoint(weight_menu_->sizeHint().width(), 0));
}

void PaintBar::set_host(QWidget* host) {
  if (parentWidget() == host) return;
  setParent(host);
  // The panel background depends on where the bar sits: docked, the toolbar shows through.
  style()->unpolish(this);
  style()->polish(this);
}

void PaintBar::assign_weights(const std::optional<vecto::core::Uuid>& selection) {
  const auto target = canvas_->rig_weight_target();
  if (!target || !target->part) return;
  // The brush radius is in world units; the binding's space can be scaled.
  double radius = paint_field_brush().radius;
  if (const auto world = editor_.session.evaluated_document().world_matrix(target->binding))
    if (const double scale = std::sqrt(std::abs(world->a * world->d - world->b * world->c)); scale > 1e-12) radius /= scale;
  const auto result = editor_.drawing_layers.assign_rig_weights(target->binding, *target->part, target->bone,
                                                                paint_field_brush().strength, selection, radius,
                                                                paint_field_brush().hardness);
  if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
  sync_panels();
}

void PaintBar::refresh_weight_controls() {
  const auto target = canvas_->rig_weight_target();
  const auto* bend = canvas_->selected_weighted_binding();
  if (!target || !bend) return;
  const auto& doc = editor_.session.document();
  const auto name = [&](const vecto::core::Uuid& id) { return QString::fromUtf8(doc.name_of(id)); };
  {
    const QSignalBlocker blocker(weight_bone_);
    std::vector<vecto::core::Uuid> route;
    for (const auto& bone : bend->rig_binding.route) route.push_back(bone.bone);
    auto rows = vecto::core::rig_weight_bone_tree(doc, route);
    // With Delta Mush on, its mask paints as one more entry after the Bones.
    if (bend->rig_binding.delta_mush) rows.push_back({route.size(), 0, true, 0});
    const auto label = [&](std::size_t bone) { return bone < route.size() ? name(route[bone]) : QStringLiteral("Delta Mush"); };
    const auto stale = [&] {
      if (weight_bone_->count() != static_cast<int>(rows.size())) return true;
      for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto at = static_cast<int>(i);
        if (weight_bone_->itemText(at) != label(rows[i].bone) ||
            weight_bone_->itemData(at, RigBoneTreeDelegate::kBoneRole).value<qulonglong>() != rows[i].bone ||
            weight_bone_->itemData(at, RigBoneTreeDelegate::kDepthRole).toInt() != rows[i].depth ||
            weight_bone_->itemData(at, RigBoneTreeDelegate::kLastRole).toBool() != rows[i].last_sibling ||
            weight_bone_->itemData(at, RigBoneTreeDelegate::kContinuingRole).toUInt() != rows[i].continuing)
          return true;
      }
      return false;
    };
    if (stale()) {
      weight_bone_->clear();
      for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const auto at = static_cast<int>(i);
        QPixmap swatch(12, 12);
        // The Delta Mush mask paints through the same rainbow as a Bone, so its swatch stays neutral.
        swatch.fill(row.bone < route.size() ? QColor::fromRgba(vecto::core::rig_weight_bone_color(row.bone))
                                            : QColor(128, 128, 128));
        weight_bone_->addItem(QIcon(swatch), label(row.bone));
        weight_bone_->setItemData(at, QVariant::fromValue<qulonglong>(row.bone), RigBoneTreeDelegate::kBoneRole);
        weight_bone_->setItemData(at, row.depth, RigBoneTreeDelegate::kDepthRole);
        weight_bone_->setItemData(at, row.last_sibling, RigBoneTreeDelegate::kLastRole);
        weight_bone_->setItemData(at, row.continuing, RigBoneTreeDelegate::kContinuingRole);
      }
      // The popup fits the deepest indented row. The closed box holds the longest name:
      // the theme's padding and arrow are not in the width Qt works out for it.
      weight_bone_->view()->setMinimumWidth(weight_bone_->view()->sizeHintForColumn(0) + 8);
      int longest = 0;
      for (const auto& row : rows) longest = std::max(longest, weight_bone_->fontMetrics().horizontalAdvance(label(row.bone)));
      weight_bone_->setMinimumWidth(std::min(longest, kWeightBoneBoxLongestName) + kWeightBoneBoxChrome);
    }
    weight_bone_->setCurrentIndex(
        weight_bone_->findData(QVariant::fromValue<qulonglong>(target->bone), RigBoneTreeDelegate::kBoneRole));
  }
  {
    const QSignalBlocker blocker(weight_part_);
    std::vector<vecto::core::Uuid> parts;
    if (bend->rig_binding.weights)
      for (const auto& part : bend->rig_binding.weights->parts) parts.push_back(part.part);
    if (parts != weight_parts_) {
      weight_parts_ = std::move(parts);
      weight_part_->clear();
      for (const auto& part : weight_parts_) weight_part_->addItem(name(part));
    }
    const auto found = target->part ? std::ranges::find(weight_parts_, *target->part) : weight_parts_.end();
    weight_part_->setCurrentIndex(found == weight_parts_.end() ? -1 : static_cast<int>(found - weight_parts_.begin()));
  }
  {
    using Mode = vecto::core::PaintFieldBrushMode;
    const auto mode = paint_field_brush().mode;
    const QSignalBlocker blocker(weight_mode_);
    weight_mode_->setCurrentIndex(mode == Mode::erase ? 1 : mode == Mode::blur ? 2 : 0);
  }
  {
    const QSignalBlocker blocker(weight_mirror_);
    weight_mirror_->setChecked(rig_weight_mirror_enabled());
  }
}

void PaintBar::refresh(bool layer, bool weights) {
  const auto& brush = paint_field_brush();
  paint_field_overlay_->setVisible(!layer && !weights);
  for (auto* widget : std::initializer_list<QWidget*>{weight_mode_, weight_bone_, weight_part_, weight_mirror_, weight_menu_button_,
                                                      weight_overlay_opacity_})
    widget->setVisible(weights);
  // Docked in the toolbar, the status bar names the mode; the row needs the room.
  paint_field_title_->setVisible(!layer && !weights);
  // On a Paint Layer the tool is already painting: there is nothing to enter.
  paint_field_toggle_->setVisible(!layer);
  if (weights) refresh_weight_controls();
  paint_layer_color_->setVisible(layer && brush.layer_mode != vecto::core::PaintStrokeMode::liquify &&
                                 brush.layer_mode != vecto::core::PaintStrokeMode::heal);
  using LayerMode = vecto::core::PaintStrokeMode;
  const auto layer_mode = brush.layer_mode;
  const bool liquify = layer_mode == LayerMode::liquify;
  const bool healing = layer_mode == LayerMode::heal;
  // Liquify moves paint with a plain smooth tip, and Strength alone sets how far.
  // Spot Healing replaces what a plain tip covers, so neither Flow nor aliasing applies.
  paint_layer_aliased_->setVisible(layer && !liquify && !healing);
  paint_layer_heal_type_->setVisible(layer && healing);
  paint_layer_heal_blend_->setVisible(layer && healing);
  paint_layer_heal_diffusion_->setVisible(layer && healing);
  paint_layer_heal_again_->setVisible(layer && healing);
  if (layer && healing) paint_layer_heal_again_->setEnabled(canvas_->can_try_another_heal());
  paint_layer_liquify_->setVisible(layer && liquify);
  paint_layer_snapshot_->setVisible(layer && liquify);
  paint_layer_snapshot_clear_->setVisible(layer && liquify);
  if (layer && liquify) paint_layer_snapshot_clear_->setEnabled(canvas_->has_liquify_snapshot());
  const bool blurring = layer_mode == LayerMode::blur || layer_mode == LayerMode::sharpen;
  const bool toning = layer_mode == LayerMode::dodge || layer_mode == LayerMode::burn;
  paint_field_mode_->setVisible(!layer && !weights);
  paint_layer_mode_->setVisible(layer);
  const bool alpha_target = layer && !editor_.paint_layers.protect_alpha_targets(editor_.session.selection().ordered).empty();
  paint_layer_protect_alpha_->setVisible(alpha_target);
  // Not blocked: the shared icon button recolors on toggled, and only a click edits the layer.
  if (alpha_target) paint_layer_protect_alpha_->setChecked(editor_.paint_layers.selection_protects_alpha());
  paint_layer_blur_size_->setVisible(layer && blurring);
  paint_layer_range_->setVisible(layer && toning);
  paint_layer_build_up_->setVisible(layer && toning);
  paint_layer_clone_aligned_->setVisible(layer && layer_mode == LayerMode::clone);
  paint_layer_clone_overlay_->setVisible(layer && layer_mode == LayerMode::clone);
  paint_layer_sample_all_->setVisible(layer && (blurring || layer_mode == LayerMode::smudge || layer_mode == LayerMode::clone || healing ||
      (layer_mode == LayerMode::paint && vecto::core::paint_brush_mixes(editor_.pencil.drawing_brush()))));
  {
    const auto& selection = editor_.session.selection();
    const auto target = layer && selection.primary && selection.ordered.size() == 1
        ? editor_.drawing_layers.exposed_paint_target(*selection.primary) : std::nullopt;
    paint_layer_through_pose_->setVisible(target && !vecto::core::rig_bindings_over(editor_.session.document(), *target).empty());
    const auto sublayers = target ? std::optional{editor_.paint_layers.drawing_sublayers(*target)} : std::nullopt;
    paint_layer_paint_on_->setVisible(sublayers && sublayers->lines != sublayers->areas);
    const QSignalBlocker blocker(paint_layer_paint_on_);
    paint_layer_paint_on_->setCurrentIndex(static_cast<int>(brush.paint_on));
  }
  // Effects rework existing pixels; the ink only paints.
  paint_layer_color_->setEnabled(layer_mode == LayerMode::paint);
  if (layer) paint_layer_color_->setColor(brush.color);
  {
    const QSignalBlocker blocker(paint_field_toggle_);
    paint_field_toggle_->setChecked(canvas_->paint_field_tool_active());
  }
  {
    const QSignalBlocker blocker(paint_field_mode_), layer_blocker(paint_layer_mode_), range_blocker(paint_layer_range_),
        liquify_blocker(paint_layer_liquify_), heal_type_blocker(paint_layer_heal_type_), heal_blend_blocker(paint_layer_heal_blend_),
        build_blocker(paint_layer_build_up_);
    paint_layer_heal_type_->setCurrentIndex(static_cast<int>(brush.heal_type));
    paint_layer_heal_blend_->setCurrentIndex(static_cast<int>(brush.heal_blend));
    paint_field_mode_->setCurrentIndex(static_cast<int>(brush.mode));
    paint_layer_mode_->setCurrentIndex(static_cast<int>(layer_mode));
    paint_layer_range_->setCurrentIndex(static_cast<int>(brush.tonal_range));
    paint_layer_liquify_->setCurrentIndex(static_cast<int>(brush.liquify_tool));
    paint_layer_build_up_->setCurrentIndex(brush.build_up ? 0 : 1);
  }
  {
    const QSignalBlocker blocker(paint_field_overlay_);
    paint_field_overlay_->setCurrentIndex(static_cast<int>(paint_field_overlay_color()));
  }
  const QString strength_label = !layer ? QStringLiteral("Strength")
      : layer_mode == LayerMode::paint || layer_mode == LayerMode::erase || layer_mode == LayerMode::clone || healing ? QStringLiteral("Opacity")
      : toning ? QStringLiteral("Exposure") : QStringLiteral("Strength");
  for (const auto& [field_widget, member, scale] : paint_field_quick_fields_) {
    if (member == &PaintFieldBrush::strength) field_widget->setFieldLabel(strength_label);
    if (member == &PaintFieldBrush::flow) field_widget->setVisible(!(layer && (liquify || healing)));
    if (vecto::ui::windows::InspectorRefresh::preserve_pending_input(field_widget, editor_)) continue;
    const QSignalBlocker blocker(field_widget);
    field_widget->setValue(brush.*member * scale);
  }
  for (const auto& [check, member] : paint_field_quick_checks_) {
    const QSignalBlocker blocker(check);
    check->setChecked(brush.*member);
  }
  // Not blocked: the shared icon button recolors on toggled, and only a click edits the brush.
  for (const auto& [button, member] : paint_field_pressure_buttons_) {
    if (member == &PaintFieldBrush::pressure_strength) button->setAccessibleName(QStringLiteral("Pen pressure controls ") + strength_label);
    button->setChecked(brush.*member);
  }
  raise();
}

void PaintBar::enterEvent(QEnterEvent* event) {
  QFrame::enterEvent(event);
  canvas_->clear_tool_pointer();
}

void PaintBar::sync_panels() { shell_.sync_panels({}); }

}  // namespace vecto_desktop
