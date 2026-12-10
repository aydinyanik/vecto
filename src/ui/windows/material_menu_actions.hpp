#pragma once
#include <functional>
#include <QtCore/QString>
class QMenu;
namespace vecto::core {struct EditorServices;}
namespace vecto::ui::windows {
void add_material_tag_action(QMenu&,core::EditorServices&,std::function<void()>,std::function<void(QString)>);
}
