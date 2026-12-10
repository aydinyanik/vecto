#pragma once
namespace vecto::core {struct Uuid;}
#include <functional>
class QDir;
class QString;
namespace vecto_desktop {
class VectoWindow;
void qualify_filament_cards(VectoWindow&,const QDir&,vecto::core::Uuid,
    const std::function<void(const QString&)>& capture,const std::function<void()>& toggle);
}
