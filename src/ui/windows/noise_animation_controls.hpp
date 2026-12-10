#pragma once
#include "noise_settings_control.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/noise_animation.hpp"
#include <memory>

namespace vecto::ui::windows {
using NoiseAnimationAddresses=std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)>;
void bind_noise_animation(NoiseSettingsControl& control,core::EditorServices& editor,
    NoiseAnimationAddresses addresses,std::function<void()> changed,std::function<void(QString)> failed,
    bool animatable=true,
    std::function<void(std::string_view,QWidget*,QWidget*)> configured={});
} // namespace vecto::ui::windows
