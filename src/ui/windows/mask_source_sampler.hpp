#pragma once
#include <functional>
#include <QtCore/QString>
class QWidget;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
// Window-owned source picking survives inspector replacement after mask creation.
void start_mask_source_sampler(core::EditorServices&, QWidget*, std::function<void()> changed,
                               std::function<void(QString)> failed);
}
