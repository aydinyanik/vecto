#pragma once
#include <QtCore/QPoint>
#include <functional>
class QMenu;
class QWidget;
namespace vecto::ui::windows {
// `effect_count`: how many selected effects the Delete action removes.
void run_hierarchy_tag_menu(QWidget*, QPoint, bool effect, int effect_count, bool component,
    const std::function<void(QMenu&)>& populate, const std::function<void()>& remove);
}
