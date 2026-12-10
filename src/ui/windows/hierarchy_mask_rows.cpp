#include "hierarchy_mask_rows.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/mask_object.hpp"

#include <QtCore/QStringList>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

bool style_component(const core::Document& document, const core::Uuid& owner, const core::Uuid& component) {
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return false;
  return std::ranges::any_of(appearance->style_tags, [&](const core::Uuid& tag_id) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
    return definition && (std::ranges::find(definition->entries, component, &core::AppearanceEntry::id) !=
                              definition->entries.end() ||
                          std::ranges::find(definition->effects, component, &core::EffectEntry::id) !=
                              definition->effects.end());
  });
}

QString operation_glyph(core::MaskOperation operation) {
  switch (operation) {
    case core::MaskOperation::intersect: return QStringLiteral("∩");
    case core::MaskOperation::unite: return QStringLiteral("∪");
    case core::MaskOperation::subtract: return QStringLiteral("−");
    case core::MaskOperation::difference: return QStringLiteral("⊕");
  }
  return {};
}

QString operation_name(core::MaskOperation operation) {
  switch (operation) {
    case core::MaskOperation::intersect: return QStringLiteral("Intersect");
    case core::MaskOperation::unite: return QStringLiteral("Add / Union");
    case core::MaskOperation::subtract: return QStringLiteral("Subtract");
    case core::MaskOperation::difference: return QStringLiteral("Difference");
  }
  return {};
}

}  // namespace

bool mask_under_component_row(const core::Document& document, const core::Uuid& id) {
  const auto* mask = document.masks.find(id);
  return mask && mask->component && mask->parent && style_component(document, *mask->parent, *mask->component);
}

std::vector<core::Uuid> component_masks(const core::Document& document, const core::Uuid& owner,
                                        const core::Uuid& component) {
  std::vector<core::Uuid> result;
  for (const auto* mask : document.masks.masks_of(owner))
    if (mask->component == component) result.push_back(mask->id);
  return result;
}

QVariantList mask_chip_values(const core::Document& document, const core::Uuid& owner, const core::Uuid& component) {
  QVariantList chips;
  for (const auto& id : component_masks(document, owner, component)) {
    const auto& mask = *document.masks.find(id);
    const auto& shared = core::mask_settings_owner(document, mask);
    QVariantMap chip;
    chip.insert(QStringLiteral("id"), QString::fromStdString(id.text()));
    chip.insert(QStringLiteral("source"), shared.source ? QString::fromStdString(shared.source->text()) : QString{});
    chip.insert(QStringLiteral("glyph"), operation_glyph(mask.mask.operation));
    chip.insert(QStringLiteral("operation"), operation_name(mask.mask.operation));
    chip.insert(QStringLiteral("enabled"), mask.enabled && mask.visibility != core::Visibility::off);
    chip.insert(QStringLiteral("linked"), mask.link.has_value());
    chip.insert(QStringLiteral("luminance"), shared.mask.interpretation == core::MaskInterpretation::luminance);
    chip.insert(QStringLiteral("invert"), shared.mask.invert);
    chip.insert(QStringLiteral("name"), QString::fromStdString(mask.name));
    chips.push_back(chip);
  }
  return chips;
}

QString mask_row_target(const core::Document& document, const core::Uuid& id) {
  const auto* mask = document.masks.find(id);
  if (!mask || !mask->component || !mask->parent || mask_under_component_row(document, id)) return {};
  if (const auto* appearance = document.appearance.appearance_of(*mask->parent))
    if (const auto entry = std::ranges::find(appearance->base_entries, *mask->component, &core::AppearanceEntry::id);
        entry != appearance->base_entries.end())
      return entry->kind == core::AppearanceEntryKind::fill ? QStringLiteral("Fill") : QStringLiteral("Stroke");
  return QStringLiteral("Inactive");
}

QString mask_chip_tooltip(const QVariantList& chips) {
  QStringList lines;
  for (const auto& value : chips) {
    const auto chip = value.toMap();
    lines.push_back(QStringLiteral("%1 · %2%3%4").arg(chip.value(QStringLiteral("name")).toString(),
        chip.value(QStringLiteral("operation")).toString(),
        chip.value(QStringLiteral("linked")).toBool() ? QStringLiteral(" · linked") : QString{},
        chip.value(QStringLiteral("enabled")).toBool() ? QString{} : QStringLiteral(" · disabled")));
  }
  lines.push_back(QStringLiteral("Click a Mask to select it · drag to move · Alt-drag to copy · Ctrl+Alt-drag to link"));
  return lines.join(QLatin1Char('\n'));
}

}  // namespace vecto::ui::windows
