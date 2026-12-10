#pragma once
// How constraint kinds present in menus and Object Manager rows (docs/features/constraints.md).
#include "vecto/core/object_constraint_settings.hpp"

#include <QtCore/QString>
#include <QtCore/QStringView>

namespace vecto::ui::windows {
// The kind's icon name (assets/app/icons) and its Create menu tooltip.
[[nodiscard]] QStringView constraint_kind_icon(core::ObjectConstraintKind) noexcept;
[[nodiscard]] QString constraint_kind_tooltip(core::ObjectConstraintKind);
}  // namespace vecto::ui::windows
