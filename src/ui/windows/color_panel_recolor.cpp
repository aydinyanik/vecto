// CPANEL-005 Recolor Selection (the Recolor page; maps onto the harmony below it).
#include "color_panel.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "color_field_picker.hpp"
#include "swatch_chip_grid.hpp"
#include "vecto/application/color_recolor.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <map>
#include <set>

namespace vecto::ui::windows {
namespace {

std::vector<SwatchChip> chips(const std::vector<core::Color>& colors) {
  std::vector<SwatchChip> result;
  for (const auto& color : colors) {
    SwatchChip chip;
    chip.source = SwatchChip::Source::recent;
    chip.color = color;
    chip.name = QString::fromStdString(core::color_hex(color));
    result.push_back(std::move(chip));
  }
  return result;
}

}  // namespace

void ColorPanel::buildRecolor(QVBoxLayout& layout) {
  auto* parent = layout.parentWidget();
  auto* row = new QHBoxLayout;
  row->setSpacing(4);
  recolor_start_ = new QPushButton(QStringLiteral("Recolor Selection"), parent);
  recolor_start_->setObjectName(QStringLiteral("ColorPanelRecolorStart"));
  recolor_start_->setToolTip(QStringLiteral("Preview the selection's colors mapped onto the harmony (hierarchy included)"));
  connect(recolor_start_, &QPushButton::clicked, this, [this] { startRecolor(); });
  row->addWidget(recolor_start_);
  recolor_apply_ = new QPushButton(QStringLiteral("Apply"), parent);
  recolor_apply_->setObjectName(QStringLiteral("ColorPanelRecolorApply"));
  recolor_apply_->setToolTip(QStringLiteral("Apply the recolor as one undo step"));
  connect(recolor_apply_, &QPushButton::clicked, this, [this] { finishRecolor(true); });
  row->addWidget(recolor_apply_);
  recolor_cancel_ = new QPushButton(QStringLiteral("Cancel"), parent);
  recolor_cancel_->setObjectName(QStringLiteral("ColorPanelRecolorCancel"));
  recolor_cancel_->setToolTip(QStringLiteral("Discard the recolor preview"));
  connect(recolor_cancel_, &QPushButton::clicked, this, [this] { finishRecolor(false); });
  row->addWidget(recolor_cancel_);
  layout.addLayout(row);
  recolor_linked_ = new QCheckBox(QStringLiteral("Recolor swatch-linked colors (unlink)"), parent);
  recolor_linked_->setObjectName(QStringLiteral("ColorPanelRecolorLinked"));
  recolor_linked_->setToolTip(QStringLiteral("Off: colors linked to a swatch keep their link and value"));
  connect(recolor_linked_, &QCheckBox::toggled, this, [this] { previewRecolor(); });
  layout.addWidget(recolor_linked_);
  recolor_from_ = new SwatchChipGrid({}, false, parent);
  recolor_from_->setObjectName(QStringLiteral("ColorPanelRecolorFrom"));
  recolor_from_->setToolTip(QStringLiteral("Current colors"));
  layout.addWidget(recolor_from_);
  recolor_to_ = new SwatchChipGrid({}, false, parent);
  recolor_to_->setObjectName(QStringLiteral("ColorPanelRecolorTo"));
  recolor_to_->setToolTip(QStringLiteral("New colors"));
  layout.addWidget(recolor_to_);
  recolor_status_ = new QLabel(parent);
  recolor_status_->setObjectName(QStringLiteral("ColorPanelRecolorStatus"));
  recolor_status_->setWordWrap(true);
  layout.addWidget(recolor_status_);
}

std::vector<ColorPanel::RecolorEntry> ColorPanel::recolorEntries() const {
  std::vector<RecolorEntry> result;
  const auto& document = editor_.session.document();
  std::vector<core::Uuid> pending(editor_.session.selection().ordered.rbegin(), editor_.session.selection().ordered.rend());
  std::set<std::string> visited;
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (!visited.insert(id.text()).second) continue;
    if (const auto* appearance = document.appearance.appearance_of(id))
      for (const auto& entry : appearance->base_entries) {
        if (!entry.enabled) continue;
        RecolorEntry item{{{core::AppearanceOwnerKind::base, appearance->owner}, entry.id}};
        const bool fill = entry.kind == core::AppearanceEntryKind::fill;
        if (fill && entry.material.type != core::FillMaterialType::solid &&
            entry.material.type != core::FillMaterialType::unknown && !entry.material.stops.empty()) {
          item.gradient = true;
          item.stops = entry.material.stops;
        } else if (!fill && entry.path_length_material && entry.path_length_material->enabled &&
                   entry.path_length_material->kind != core::PathLengthMaterialKind::unknown &&
                   !entry.path_length_material->stops.empty()) {
          item.gradient = item.path = true;
          item.stops = entry.path_length_material->stops;
        } else if (entry.kind == core::AppearanceEntryKind::fill || entry.kind == core::AppearanceEntryKind::stroke) {
          item.color = entry.color;
        } else {
          continue;
        }
        result.push_back(std::move(item));
      }
    if (const auto* children = document.children_of(id))
      for (auto child = children->rbegin(); child != children->rend(); ++child) pending.push_back(*child);
  }
  return result;
}

void ColorPanel::startRecolor() {
  if (recolor_active_ || editor_.session.transaction_active()) return;
  recolor_entries_ = recolorEntries();
  recolor_sources_.clear();
  const auto add = [this](core::Color color) {
    if (std::ranges::find(recolor_sources_, color) == recolor_sources_.end()) recolor_sources_.push_back(color);
  };
  for (const auto& entry : recolor_entries_) {
    if (!entry.gradient) add(entry.color);
    for (const auto& stop : entry.stops) add(stop.color);
  }
  if (recolor_sources_.empty()) {
    recolor_status_->setText(QStringLiteral("The selection has no Fill or Stroke colors"));
    return;
  }
  // The harmony base stays the artwork's most chromatic color while previewing.
  recolor_base_ = *std::ranges::max_element(recolor_sources_, {}, [](core::Color color) {
    return core::animation_oklch(color).chroma;
  });
  recolor_selection_ = editor_.session.selection().ordered;
  recolor_active_ = true;
  refreshHarmony();
  previewRecolor();
  refreshRecolor();
}

void ColorPanel::previewRecolor() {
  if (!recolor_active_) return;
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  auto result = editor_.session.begin_transaction("Recolor Selection");
  if (!result.ok) { report(result); recolor_active_ = false; return; }
  recolor_harmony_ = harmony_colors_;
  const auto targets = application::recolor_to_harmony(recolor_sources_, harmony_colors_, gamut());
  const auto mapped = [&](core::Color color) {
    const auto found = std::ranges::find(recolor_sources_, color);
    return found == recolor_sources_.end() ? color : targets[static_cast<std::size_t>(found - recolor_sources_.begin())];
  };
  const bool unlink = recolor_linked_->isChecked();
  std::vector<core::AnimationPropertyAddress> linked;
  std::map<std::string, std::pair<core::Color, std::vector<core::AppearanceEntrySelection>>> solids;
  std::size_t kept{};
  for (const auto& entry : recolor_entries_) {
    if (entry.gradient) continue;
    const core::AnimationPropertyAddress address{entry.selection.target.id,
                                                 core::appearance_color_animation_property(entry.selection.entry)};
    if (core::swatch_link(editor_.session.document(), address)) {
      if (!unlink) { ++kept; continue; }
      linked.push_back(address);
    }
    const auto color = mapped(entry.color);
    auto& group = solids[core::color_serialized(color)];
    group.first = color;
    group.second.push_back(entry.selection);
  }
  if (!linked.empty()) result = editor_.swatches.make_swatch_links_unique(linked);
  for (const auto& [key, group] : solids) {
    if (!result.ok) break;
    core::AppearanceProperties properties;
    properties.color = group.first;
    result = editor_.appearance.set_appearance_properties(group.second, properties, "Recolor Selection");
  }
  for (const auto& entry : recolor_entries_) {
    if (!result.ok || !entry.gradient) continue;
    auto stops = entry.stops;
    for (auto& stop : stops) stop.color = mapped(stop.color);
    result = editor_.appearance.set_gradient_value({entry.selection}, stops, entry.path);
  }
  if (!result.ok) {
    (void)editor_.session.cancel_transaction();
    recolor_active_ = false;
    report(result);
    return;
  }
  recolor_from_->setChips(chips(recolor_sources_), false, false);
  recolor_to_->setChips(chips(targets), false, false);
  recolor_status_->setText(QStringLiteral("%1 colors → %2 harmony colors%3")
      .arg(recolor_sources_.size()).arg(harmony_colors_.size())
      .arg(kept ? QStringLiteral(" · %1 swatch-linked kept").arg(kept) : QString{}));
  if (callbacks_.preview) callbacks_.preview();
}

void ColorPanel::finishRecolor(bool apply) {
  if (!recolor_active_) return;
  recolor_active_ = false;
  recolor_base_.reset();
  recolor_harmony_.clear();
  recolor_entries_.clear();
  recolor_from_->setChips({}, false, false);
  recolor_to_->setChips({}, false, false);
  recolor_status_->clear();
  if (editor_.session.transaction_active()) {
    if (apply) report(editor_.session.commit_transaction());
    else {
      (void)editor_.session.cancel_transaction();
      if (callbacks_.changed) callbacks_.changed();
    }
  }
  refreshRecolor();
}

void ColorPanel::refreshRecolor() {
  if (!recolor_start_) return;
  // Any selection change abandons the preview rather than recoloring new objects.
  if (recolor_active_ && editor_.session.selection().ordered != recolor_selection_) finishRecolor(false);
  recolor_start_->setVisible(!recolor_active_);
  recolor_start_->setEnabled(!editor_.session.selection().ordered.empty());
  recolor_apply_->setVisible(recolor_active_);
  recolor_cancel_->setVisible(recolor_active_);
  recolor_linked_->setVisible(recolor_active_);
  recolor_from_->setVisible(recolor_active_);
  recolor_to_->setVisible(recolor_active_);
  if (recolor_active_) picker_->setFieldMarkers(recolor_sources_);
  // A harmony edit during the preview rebuilds it from the captured sources.
  if (recolor_active_ && recolor_harmony_ != harmony_colors_) previewRecolor();
}

void ColorPanel::hideEvent(QHideEvent* event) {
  finishRecolor(false);
  QWidget::hideEvent(event);
}

}  // namespace vecto::ui::windows
