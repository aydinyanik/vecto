// CPANEL-002 harmonies: rule, spread, hue-strip markers and the harmony strip.
#include "color_panel.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include "attribute_group_header.hpp"
#include "color_field_picker.hpp"
#include "swatch_chip_grid.hpp"
#include "swatches_panel.hpp"
#include "../numeric_field.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <cmath>

namespace vecto::ui::windows {
namespace {

QString rule_label(application::HarmonyRule rule) {
  const auto name = application::harmony_rule_name(rule);
  return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

// Signed offset in (-180, 180].
double signed_offset(double degrees) {
  degrees = core::wrap_color_hue(degrees);
  return degrees > 180 ? degrees - 360 : degrees;
}

}  // namespace

QWidget* ColorPanel::buildHarmony() {
  auto* page = new QWidget(pages_->parentWidget());
  page->setObjectName(QStringLiteral("ColorPanelHarmony"));
  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(0, 4, 0, 0);
  layout->setSpacing(6);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Harmony"), page));
  auto* row = new QHBoxLayout;
  row->setSpacing(4);
  rule_combo_ = new QComboBox(page);
  rule_combo_->setObjectName(QStringLiteral("ColorPanelHarmonyRule"));
  rule_combo_->setAccessibleName(QStringLiteral("Harmony rule"));
  rule_combo_->setToolTip(QStringLiteral("Harmony rule; drag the markers on the hue strip to adjust"));
  for (const auto rule : application::kHarmonyRules) rule_combo_->addItem(rule_label(rule), static_cast<int>(rule));
  rule_combo_->setCurrentIndex(rule_combo_->findData(static_cast<int>(rule_)));
  rule_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  connect(rule_combo_, &QComboBox::activated, this, [this](int index) {
    setHarmonyRule(static_cast<application::HarmonyRule>(rule_combo_->itemData(index).toInt()));
  });
  row->addWidget(rule_combo_, 1);
  spread_field_ = new ui::ScrubbableDoubleSpinBox(page);
  spread_field_->setObjectName(QStringLiteral("ColorPanelHarmonySpread"));
  spread_field_->setFieldLabel(QStringLiteral("Spread"));
  spread_field_->setRange(1, 89);
  spread_field_->setDecimals(1);
  spread_field_->setSingleStep(1);
  spread_field_->setScrubModifierSteps(.1, 5);
  spread_field_->setSuffix(QStringLiteral("°"));
  spread_field_->setDefaultValue(30);
  spread_field_->setValue(spread_);
  spread_field_->setAccessibleName(QStringLiteral("Harmony spread angle"));
  spread_field_->setFixedWidth(116);
  connect(spread_field_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_) return;
    spread_ = value;
    storeOptions();
    refreshHarmony();
    refreshRecolor();
  });
  row->addWidget(spread_field_);
  layout->addLayout(row);

  auto* style = new QComboBox(page);
  style->setObjectName(QStringLiteral("ColorPanelHarmonyStyle"));
  style->setAccessibleName(QStringLiteral("Harmony palette style"));
  style->addItem(QStringLiteral("Vibrant · accents and tonal contrast"), static_cast<int>(application::HarmonyStyle::vibrant));
  style->addItem(QStringLiteral("Faithful · match the source color"), static_cast<int>(application::HarmonyStyle::faithful));
  style->setCurrentIndex(style->findData(static_cast<int>(harmony_style_)));
  style->setToolTip(QStringLiteral("Vibrant pairs stronger colors with deep tones and light tints; Faithful follows the source color. Both keep the base chip unchanged."));
  connect(style, &QComboBox::activated, this, [this, style](int index) {
    harmony_style_ = static_cast<application::HarmonyStyle>(style->itemData(index).toInt());
    storeOptions();
    refreshHarmony();
    refreshRecolor();
  });
  layout->addWidget(style);

  harmony_grid_ = new SwatchChipGrid({
      .hovered = [this](int index) {
        const auto& chips = harmony_grid_->chips();
        swatches_.previewPaletteChip(index >= 0 && index < static_cast<int>(chips.size())
                                         ? &chips[static_cast<std::size_t>(index)] : nullptr);
      },
      .clicked = [this](int index, Qt::KeyboardModifiers modifiers) {
        if (index < 0 || index >= static_cast<int>(harmony_grid_->chips().size())) return;
        (void)swatches_.applyPaletteChip(harmony_grid_->chips()[static_cast<std::size_t>(index)],
                                         modifiers.testFlag(Qt::AltModifier));
      },
      .activated = {},
      .context = [this](int index, QPoint global) {
        if (index < 0 || index >= static_cast<int>(harmony_grid_->chips().size())) return;
        const auto chip = harmony_grid_->chips()[static_cast<std::size_t>(index)];
        swatches_.previewPaletteChip(nullptr);
        QMenu menu(this);
        const bool stroke = strokeActive();
        menu.addAction(stroke ? QStringLiteral("Apply to Stroke") : QStringLiteral("Apply to Fill"), this,
                       [this, chip] { (void)swatches_.applyPaletteChip(chip, false); });
        menu.addAction(stroke ? QStringLiteral("Apply to Fill") : QStringLiteral("Apply to Stroke"), this,
                       [this, chip] { (void)swatches_.applyPaletteChip(chip, true); });
        menu.addSeparator();
        menu.addAction(QStringLiteral("Add to Swatches"), this, [this, chip] {
          report(editor_.swatches.create_swatch(core::color_hex(chip.color), chip.color));
        });
        menu.addAction(QStringLiteral("Add Harmony to Swatches"), this, [this] { addHarmonyToSwatches(); });
        menu.exec(global);
      },
      .dropped = {}}, false, page);
  harmony_grid_->setObjectName(QStringLiteral("ColorPanelHarmonyStrip"));
  harmony_grid_->setFlush(true);
  harmony_grid_->setToolTip(QStringLiteral(
      "Click to apply (Alt: other target) · drag onto objects or Swatches · right-click for more"));
  layout->addWidget(harmony_grid_);
  auto* add = new QPushButton(QStringLiteral("Add Harmony to Swatches"), page);
  add->setObjectName(QStringLiteral("ColorPanelHarmonyAdd"));
  add->setToolTip(QStringLiteral("Create a swatch group from the harmony colors"));
  connect(add, &QPushButton::clicked, this, [this] { addHarmonyToSwatches(); });
  layout->addWidget(add);
  return page;
}

void ColorPanel::setHarmonyRule(application::HarmonyRule rule) {
  if (rule == application::HarmonyRule::custom && custom_.empty())
    custom_ = application::harmony_members(rule_, spread_);
  rule_ = rule;
  if (rule_combo_) rule_combo_->setCurrentIndex(rule_combo_->findData(static_cast<int>(rule)));
  storeOptions();
  refreshHarmony();
  refreshRecolor();
}

void ColorPanel::refreshHarmony(std::optional<core::Color> preview) {
  if (!harmony_grid_) return;
  spread_field_->setVisible(application::harmony_rule_has_spread(rule_));
  if (std::abs(spread_field_->value() - spread_) > 1e-9) {
    const bool was = refreshing_;
    refreshing_ = true;
    spread_field_->setValue(spread_);
    refreshing_ = was;
  }
  // A live picker drag passes its preview color, so markers follow the pointer.
  const core::Color base = recolor_base_ ? *recolor_base_
                         : preview ? *preview : activeColor().value_or(picker_->color());
  const auto members = application::harmony_members(rule_, spread_, custom_);
  harmony_colors_ = application::harmony_colors(base, members, wheel_kind_, gamut(), harmony_style_);
  const double base_hue = application::color_wheel_hue(base, wheel_kind_);
  const bool draggable = rule_ != application::HarmonyRule::monochromatic && rule_ != application::HarmonyRule::shades;
  std::vector<ColorFieldPicker::HarmonyMarker> markers;
  std::vector<SwatchChip> chips;
  for (std::size_t i = 0; i < harmony_colors_.size(); ++i) {
    // The marker sits at the member's rule angle even when gamut mapping moved it.
    markers.push_back({harmony_colors_[i], core::wrap_color_hue(base_hue + members[i].hue_offset), draggable});
    SwatchChip chip;
    chip.source = SwatchChip::Source::recent;
    chip.color = harmony_colors_[i];
    chip.name = i == 0 ? QStringLiteral("Base") : rule_label(rule_) + QStringLiteral(" %1").arg(i);
    chips.push_back(std::move(chip));
  }
  picker_->setHarmony(std::move(markers));
  if (chips != harmony_grid_->chips()) harmony_grid_->setChips(std::move(chips), false, true);
}

void ColorPanel::harmonyDragged(int index, double hue) {
  const auto members = application::harmony_members(rule_, spread_, custom_);
  if (index <= 0 || index >= static_cast<int>(members.size())) return;
  const core::Color base = recolor_base_ ? *recolor_base_ : activeColor().value_or(picker_->color());
  const double offset = signed_offset(hue - application::color_wheel_hue(base, wheel_kind_));
  const auto set_spread = [this](double value) { spread_ = std::clamp(value, 1.0, 89.0); };
  using application::HarmonyRule;
  if (rule_ == HarmonyRule::analogous) {
    set_spread(std::abs(offset) / (index >= 3 ? 2 : 1));
  } else if (rule_ == HarmonyRule::split_complementary) {
    set_spread(180 - std::abs(offset));
  } else if (rule_ == HarmonyRule::rectangle && index != 2) {
    set_spread(index == 1 ? std::abs(offset) / 2 : (180 - std::abs(offset)) / 2);
  } else {
    // Any other drag frees the members into a Custom harmony.
    custom_ = members;
    custom_[static_cast<std::size_t>(index)].hue_offset = offset;
    rule_ = HarmonyRule::custom;
    if (rule_combo_) rule_combo_->setCurrentIndex(rule_combo_->findData(static_cast<int>(rule_)));
  }
  storeOptions();
  refreshHarmony();
  refreshRecolor();
}

void ColorPanel::addHarmonyToSwatches() {
  if (harmony_colors_.empty() || editor_.session.transaction_active()) return;
  auto result = editor_.session.begin_transaction("Add Harmony to Swatches");
  if (!result.ok) { report(result); return; }
  core::Uuid group;
  const auto name = rule_label(rule_).toStdString();
  result = editor_.swatches.create_swatch_group(name + " Harmony", &group);
  for (std::size_t i = 0; result.ok && i < harmony_colors_.size(); ++i)
    result = editor_.swatches.create_swatch(name + " " + std::to_string(i + 1), harmony_colors_[i],
                                   core::SwatchType::global, group);
  if (!result.ok) {
    (void)editor_.session.cancel_transaction();
    report(result);
    return;
  }
  report(editor_.session.commit_transaction());
}

}  // namespace vecto::ui::windows
