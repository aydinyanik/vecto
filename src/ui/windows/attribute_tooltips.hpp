#pragma once
#include <QtCore/QString>

namespace vecto::ui::windows {
// Plain authored text shared verbatim with the generated manual.
QString attribute_tooltip(const QString& property);
// The same text for a menu action: wrapped, so a long description is not cut off.
QString attribute_action_tooltip(const QString& property);
}
