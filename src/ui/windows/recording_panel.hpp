#pragma once
#include <QtCore/QString>
#include <QtCore/QJsonObject>
#include <functional>
class QWidget;
class QMenu;
namespace vecto::ui::windows {
void install_recording_actions(QMenu*, QWidget*, std::function<void(const QString&)> import);
QJsonObject recording_command(QWidget*, const QString& action, const QJsonObject& params);
}
