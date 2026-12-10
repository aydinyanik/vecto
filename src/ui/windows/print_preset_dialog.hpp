#pragma once
#include <QtCore/QJsonObject>
#include <optional>
class QWidget;
namespace vecto_desktop {
class PrintController;
std::optional<QJsonObject> show_print_presets(QWidget*, PrintController&, const QString& captured_job);
}
