#pragma once
#include <functional>
#include <QtCore/QModelIndex>
#include <QtCore/QString>
class QTreeView;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
// Activates an action painted by the same delegate as + Effect.
void activate_particle_row(QTreeView&, const QModelIndex&, int action, core::EditorServices&,
                          const std::function<void()>&, const std::function<void(QString)>&);
}
