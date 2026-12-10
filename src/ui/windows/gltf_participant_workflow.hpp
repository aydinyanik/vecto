#pragma once
#include <functional>
namespace vecto::core {struct Uuid;}
class QDir;
class QString;
namespace vecto_desktop {
class VectoWindow;
void qualify_filament_participant(VectoWindow&,const QDir&,vecto::core::Uuid layer,vecto::core::Uuid original,
    const std::function<void(const QString&)>& capture,const std::function<void()>& toggle);
}
