#pragma once

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonObject>
#include <QtCore/QSysInfo>
#include <QtCore/QThread>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QWidget>
#ifdef _WIN32
#include "live_ui_evidence.hpp"
#include <psapi.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace vecto::ui::windows {

double motion_path_private_bytes();

#ifndef _WIN32
QImage externally_composed_native_widget(QWidget& widget);
#endif

QJsonObject motion_path_process_resources();

QJsonObject motion_path_platform_metadata(const QWidget& widget);

}  // namespace vecto::ui::windows
