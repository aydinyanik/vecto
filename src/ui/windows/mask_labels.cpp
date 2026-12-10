#include "mask_labels.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <QtCore/QStringList>

namespace vecto::ui::windows {

QString mask_row_label(const core::Document& document, const core::Uuid& definition,
                              const core::EffectEntry& mask) {
  const auto* source = mask.mask_source ? document.object_of(*mask.mask_source) : nullptr;
  QStringList categories;
  for (const auto& [category,label] : std::array<std::pair<core::MaskTarget,const char*>,5>{{
      {core::MaskTarget::object,"Object"},{core::MaskTarget::fill,"Fill"},{core::MaskTarget::stroke,"Stroke"},
      {core::MaskTarget::effect,"FX"},{core::MaskTarget::group,"FX Groups"}}})
    if (core::mask_targets(mask.mask.target,category)) categories.push_back(QString::fromUtf8(label));
  QString target = categories.empty() ? QStringLiteral("None") : categories.join(" + ");
  if (core::mask_targets(mask.mask.target,core::MaskTarget::effect | core::MaskTarget::group) && mask.mask_target)
    if (const auto* effects = document.effects.effect_entries(definition)) {
      const auto found = std::ranges::find(*effects, *mask.mask_target, &core::EffectEntry::id);
      if (found != effects->end()) target = found->type == core::EffectType::group ? QString::fromStdString(found->group_name) :
          QStringLiteral("FX %1 · %2").arg(found-effects->begin()+1).arg(QString::fromUtf8(core::effect_type_display_name(found->type).data()));
    }
  return (mask.mask.placement==core::MaskPlacement::occluder ? QStringLiteral("Occluder: %1 · %2") : QStringLiteral("Mask: %1 · %2")).arg(source ? QString::fromStdString(source->name) : QStringLiteral("None"), target);
}

}  // namespace vecto::ui::windows
