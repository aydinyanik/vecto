#include "noise_animation_controls.hpp"

namespace vecto::ui::windows {

void bind_noise_animation(NoiseSettingsControl& control,core::EditorServices& editor,
    NoiseAnimationAddresses addresses,std::function<void()> changed,std::function<void(QString)> failed,
    bool animatable,
    std::function<void(std::string_view,QWidget*,QWidget*)> configured) {
  auto bindings=std::make_shared<AuthoredControlBindings>();
  control.configureLeadingWidgets([&,addresses,changed,failed,bindings,animatable,configured](std::string_view name,QWidget* field,QWidget* parent)->QWidget* {
    const std::string property(name);
    auto* key=bindings->leading(editor,field,
        {.animatable=animatable,.addresses=[addresses,property]{return addresses(property);}},changed,failed,parent);
    if(key) {
      key->setProperty("noiseAnimationField",QString::fromStdString(property));
      key->setProperty("noiseAnimationControl",field->objectName());
    }
    if(configured) configured(name,field,parent);
    return key;
  },[bindings]{bindings->refresh();});
}

}  // namespace vecto::ui::windows
