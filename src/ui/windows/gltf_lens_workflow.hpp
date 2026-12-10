#pragma once
#include <functional>
namespace vecto::core {struct Uuid;}
class QDir;
class QString;
namespace vecto_desktop {
class VectoWindow;
void qualify_filament_lens(VectoWindow&,const QDir&,vecto::core::Uuid,vecto::core::Uuid,
    const std::function<void(const QString&)>&,const std::function<void()>&);
}
