#pragma once

#include "vecto/core/hierarchy_animation.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include <QtCore/QEventLoop>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QCursor>
#include <QtWidgets/QMenu>
#include <optional>

namespace vecto::ui::windows {
class HierarchyAnimationMenu final : public QMenu {
public:
  using QMenu::QMenu;
protected:
  void paintEvent(QPaintEvent* event) override;
};

std::optional<core::HierarchyAnimationMode> choose_hierarchy_animation(
    QWidget* parent, const core::HierarchyAnimationChoices& choices);
} // namespace vecto::ui::windows
