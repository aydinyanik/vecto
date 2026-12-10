#pragma once
#include "vecto/core/appearance.hpp"
#include "effect_menu_preview.hpp"
#include <QtCore/QVariant>
#include <QtWidgets/QMenu>
#include <functional>

namespace vecto::ui::windows {
// The single FX creation catalog for Appearance, Object Manager, toolbar and Create.
// Prefixes scope QObject names only; every surface gets the same entries and order.
// `include`, when set, keeps only the kinds it accepts (an FX Graph's Add menu) and
// drops categories left empty.
void populate_effect_menu(QMenu* fx_menu,
                                 std::function<void(core::EffectType)> add_effect,
                                  const QString& action_prefix = QStringLiteral("Appearance"),
                                  const QString& menu_prefix = QStringLiteral("Appearance"),
                                  EffectMenuPreview preview = {},
                                  std::function<bool(core::EffectType)> include = {});
}  // namespace vecto::ui::windows
