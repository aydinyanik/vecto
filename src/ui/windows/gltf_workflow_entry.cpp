// Focused regression entry hook; the executable uses production desktop_main.cpp.
#include "gltf_workflow_smoke.hpp"
#include "desktop_window.hpp"
#include <QtCore/QTemporaryDir>
namespace {
void schedule_gltf_workflow() {
  static QTemporaryDir settings;
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
  QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,settings.path());
  auto* timer=new QTimer(QCoreApplication::instance());
  QObject::connect(timer,&QTimer::timeout,timer,[timer] {
    const auto args=QCoreApplication::arguments();
    if(args.size()!=3) {std::fprintf(stderr,"Expected evidence directory and glTF source\n");QApplication::exit(2);return;}
    for(auto* widget:QApplication::topLevelWidgets())
      if(auto* window=dynamic_cast<vecto_desktop::VectoWindow*>(widget);window && window->isVisible() && window->canvas().metrics().frames_presented>0) {
        timer->stop();vecto_desktop::run_gltf_workflow_smoke(*window,args[1],args[2]);return;
      }
  });
  timer->start(100);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule_gltf_workflow)
