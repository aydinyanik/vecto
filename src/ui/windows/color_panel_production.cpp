// CPANEL-003 print checks: press gamut, ink coverage and production blacks. They
// need a document CMYK profile: the uncalibrated fallback reproduces every sRGB
// color, so without a profile there is nothing meaningful to check.
#include "color_panel.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/color_commands.hpp"

#include "color_field_picker.hpp"
#include "color_picker_support.hpp"
#include "swatch_chip_grid.hpp"
#include "swatch_link_ui.hpp"
#include "vecto/application/color_metrics.hpp"
#include "vecto/core/cmyk_conversion.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {

// Common sheetfed coated limit; profiles with lower limits flag earlier in proofing.
constexpr double kInkLimit = 300;

QString status_style(bool warning) { return warning ? QStringLiteral("color:#E8A13A;") : QString{}; }

}  // namespace

QWidget* ColorPanel::buildProduction() {
  auto* page = new QWidget(pages_);
  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(0, 4, 0, 0);
  layout->setSpacing(6);
  auto* missing = new QLabel(QStringLiteral("Set a document CMYK profile to check print colors."), page);
  missing->setObjectName(QStringLiteral("ColorPanelPrintMissing"));
  missing->setWordWrap(true);
  print_missing_ = missing;
  layout->addWidget(missing);

  print_checks_ = new QWidget(page);
  auto* checks = new QVBoxLayout(print_checks_);
  checks->setContentsMargins(0, 0, 0, 0);
  checks->setSpacing(6);
  print_all_keys_ = new QCheckBox(QStringLiteral("All gradient keys"), print_checks_);
  print_all_keys_->setObjectName(QStringLiteral("ColorPanelPrintAllKeys"));
  print_all_keys_->setToolTip(QStringLiteral(
      "Check every key in the selected Fill or Stroke gradients. Orange corners mark out-of-gamut colors."));
  print_all_keys_->setChecked(true);
  connect(print_all_keys_, &QCheckBox::toggled, this, [this] { refreshProduction(); });
  checks->addWidget(print_all_keys_);
  print_status_ = new QLabel(print_checks_);
  print_status_->setObjectName(QStringLiteral("ColorPanelPrintStatus"));
  print_status_->setWordWrap(true);
  checks->addWidget(print_status_);
  print_keys_ = new SwatchChipGrid({}, false, print_checks_);
  print_keys_->setObjectName(QStringLiteral("ColorPanelPrintKeys"));
  checks->addWidget(print_keys_);
  ink_status_ = new QLabel(print_checks_);
  ink_status_->setObjectName(QStringLiteral("ColorPanelInkStatus"));
  ink_status_->setWordWrap(true);
  checks->addWidget(ink_status_);
  auto* actions = new QHBoxLayout;
  actions->setSpacing(4);
  printable_ = new QPushButton(QStringLiteral("Make Printable"), print_checks_);
  printable_->setObjectName(QStringLiteral("ColorPanelMakePrintable"));
  printable_->setToolTip(QStringLiteral(
      "Map out-of-gamut colors to CMYK inks using the document profile (relative colorimetric with black-point "
      "compensation). This can reduce saturation; it is not a minimum-color-difference search."));
  connect(printable_, &QPushButton::clicked, this, [this] { snapToPrintable(); });
  actions->addWidget(printable_);
  print_ink_actions_ = new QWidget(print_checks_);
  auto* inks = new QHBoxLayout(print_ink_actions_);
  inks->setContentsMargins(0, 0, 0, 0);
  inks->setSpacing(4);
  auto* black = new QPushButton(QStringLiteral("100 K"), print_ink_actions_);
  black->setObjectName(QStringLiteral("ColorPanelPureBlack"));
  black->setAccessibleName(QStringLiteral("Apply pure black ink (100 K)"));
  black->setToolTip(QStringLiteral("Apply pure black ink (0/0/0/100)"));
  connect(black, &QPushButton::clicked, this, [this] { applyColor(application::pure_black_ink()); });
  inks->addWidget(black);
  auto* rich = new QPushButton(QStringLiteral("Rich Black"), print_ink_actions_);
  rich->setObjectName(QStringLiteral("ColorPanelRichBlack"));
  rich->setToolTip(QStringLiteral("Apply rich black ink (60/40/40/100)"));
  connect(rich, &QPushButton::clicked, this, [this] { applyColor(application::rich_black_ink()); });
  inks->addWidget(rich);
  actions->addWidget(print_ink_actions_);
  checks->addLayout(actions);
  print_overlay_ = new QCheckBox(QStringLiteral("Mark unprintable colors in the picker"), print_checks_);
  print_overlay_->setObjectName(QStringLiteral("ColorPanelPrintOverlay"));
  connect(print_overlay_, &QCheckBox::toggled, this, [this](bool on) {
    picker_->setPrintGamut(on ? ColorFieldPicker::PrintTest([this](const std::vector<core::Color>& colors) {
      return printable(colors);
    }) : ColorFieldPicker::PrintTest{});
  });
  checks->addWidget(print_overlay_);
  layout->addWidget(print_checks_);
  layout->addStretch(1);
  return page;
}

bool ColorPanel::hasPressProfile() const { return core::document_cmyk_converter(editor_.session.document()) != nullptr; }

std::vector<char> ColorPanel::printable(const std::vector<core::Color>& colors) const {
  core::CmykConversionScope scope(editor_.session.document());
  std::vector<char> result;
  result.reserve(colors.size());
  for (const auto& color : colors) result.push_back(application::print_fit(color).printable);
  return result;
}

void ColorPanel::snapToPrintable() {
  if (!hasPressProfile() || editor_.session.transaction_active()) return;
  if (print_all_keys_->isChecked() && gradientTarget()) {
    snapGradientToPrintable();
    return;
  }
  const auto active = activeColor();
  if (!active) return;
  core::CmykConversionScope scope(editor_.session.document());
  // Retain the mapped ink recipe: converting it back to document RGB can clip
  // press colors and cause another lossy RGB-to-CMYK conversion on the next check.
  auto reproduction = application::print_fit(*active).printable_color;
  reproduction.alpha = active->alpha;
  applyColor(reproduction);
}

void ColorPanel::snapGradientToPrintable() {
  core::CmykConversionScope scope(editor_.session.document());
  std::vector<core::AnimationSample> edits;
  for (const auto& address : gradientColorAddresses()) {
    const auto color = displayed_color_value(editor_, address);
    if (!color) continue;
    const auto fit = application::print_fit(*color);
    if (!fit.printable) edits.push_back({{}, address.owner, address.property, fit.printable_color});
  }
  // The shared command edits each owner's sampled color independently, routes
  // linked swatches and active tracks, and publishes atomically in one undo step.
  if (!edits.empty()) report(editor_.colors.edit_color_values(edits, "Make Gradient Keys Printable"));
}

void ColorPanel::refreshProduction() {
  if (!print_status_) return;
  const bool press = hasPressProfile();
  print_missing_->setVisible(!press);
  print_checks_->setVisible(press);
  if (!press) {
    if (print_overlay_->isChecked()) print_overlay_->setChecked(false);
    return;
  }
  const auto addresses = gradientColorAddresses();
  print_all_keys_->setVisible(!addresses.empty());
  const bool all_keys = !addresses.empty() && print_all_keys_->isChecked();
  print_keys_->setVisible(all_keys);
  print_ink_actions_->setVisible(!all_keys);
  ink_status_->setVisible(!all_keys);
  printable_->setText(all_keys ? QStringLiteral("Make All Printable") : QStringLiteral("Make Printable"));
  core::CmykConversionScope scope(editor_.session.document());
  const auto profile = document_cmyk_profile_label(*this);
  if (all_keys) {
    std::vector<SwatchChip> chips;
    int outside{};
    for (const auto& address : addresses) {
      const auto color = displayed_color_value(editor_, address);
      if (!color) continue;
      const auto fit = application::print_fit(*color);
      outside += !fit.printable;
      SwatchChip chip;
      chip.source = SwatchChip::Source::document;
      // The retained grid paints later, outside this document's CMYK scope.
      chip.color = core::color_in_space(*color, core::ColorSpace::linear_srgb);
      chip.out_of_gamut = !fit.printable;
      chip.name = QStringLiteral("Key %1 · %2").arg(chips.size() + 1).arg(fit.printable
          ? QStringLiteral("Printable in %1").arg(profile)
          : QStringLiteral("Outside %1 · ΔE00 %2").arg(profile).arg(fit.delta_e, 0, 'f', 1));
      chips.push_back(std::move(chip));
    }
    print_status_->setText(QStringLiteral("%1 of %2 keys outside %3 · orange marks").arg(outside).arg(chips.size()).arg(profile));
    print_status_->setStyleSheet(status_style(outside != 0));
    print_keys_->setChips(std::move(chips), false, true);
    printable_->setEnabled(outside != 0 && !editor_.session.transaction_active());
    return;
  }
  print_keys_->setChips({}, false, true);
  const auto active = activeColor();
  printable_->setEnabled(false);
  if (!active) {
    print_status_->setText(QStringLiteral("Select one color to check it"));
    print_status_->setStyleSheet({});
    ink_status_->clear();
    return;
  }
  const auto color = *active;
  const auto fit = application::print_fit(color);
  print_status_->setText(fit.printable ? QStringLiteral("Printable in %1").arg(profile)
                                       : QStringLiteral("Outside %1 · ΔE00 %2").arg(profile).arg(fit.delta_e, 0, 'f', 1));
  print_status_->setStyleSheet(status_style(!fit.printable));
  printable_->setEnabled(!fit.printable && !editor_.session.transaction_active());
  const auto ink = core::color_in_space(color, core::ColorSpace::cmyk);
  const double coverage = application::total_ink_coverage(color);
  ink_status_->setText(QStringLiteral("Ink %1%  (C %2  M %3  Y %4  K %5)%6")
                           .arg(coverage, 0, 'f', 0).arg(ink.red * 100, 0, 'f', 0).arg(ink.green * 100, 0, 'f', 0)
                           .arg(ink.blue * 100, 0, 'f', 0).arg(ink.black * 100, 0, 'f', 0)
                           .arg(coverage > kInkLimit ? QStringLiteral("  · over %1% limit").arg(kInkLimit, 0, 'f', 0)
                                                     : QString{}));
  ink_status_->setStyleSheet(status_style(coverage > kInkLimit));
}

}  // namespace vecto::ui::windows
