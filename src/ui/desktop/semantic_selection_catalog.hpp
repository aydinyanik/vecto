#pragma once
#include "vecto/core/semantic_selection.hpp"
#include <QtCore/QString>
#include <functional>
#include <vector>

class QMenu;
class QObject;
namespace vecto_desktop {
struct SemanticSelectionChoice final {
  QString group, label;
  vecto::core::SemanticCondition condition;
};
[[nodiscard]] std::vector<SemanticSelectionChoice> semantic_selection_choices();
void semantic_selection_menu(QMenu&, QObject*,
    const std::function<void(vecto::core::SemanticCondition)>&);
[[nodiscard]] QString semantic_selection_label(const vecto::core::SemanticCondition&);
} // namespace vecto_desktop
