#pragma once
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/text_effector.hpp"
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <functional>

class QMenu;
class QWidget;

namespace vecto::ui::windows {
struct ModifierTargetOption final {
  std::string property;
  QString label;
  QStringList groups{};
  bool included_in_all{true};
};

// Shared by the Fields list and inline authored-attribute bindings.
std::vector<ModifierTargetOption> field_target_options(
    const core::Document& document, const core::Uuid& owner);

// Switches the nearest enclosing inspector tabs to the Fields list showing `owner`
// and selects `layer` there. Returns false when no such list is available.
bool reveal_field_layer(QWidget* from, const core::Uuid& owner, const core::Uuid& layer);

// Fills `menu` with the shared Field creation catalog, one submenu per category,
// listing only the kinds `accepts` allows; choosing one calls `create`.
void add_field_creation_actions(QMenu& menu, const std::function<bool(core::FieldKind)>& accepts,
                                std::function<void(core::FieldKind)> create);
} // namespace vecto::ui::windows
