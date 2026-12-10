#pragma once

#include "vecto/core/animation_procedure.hpp"
#include <QtCore/QStringList>
#include <array>

namespace vecto::ui::windows {
QString motionPresetLabel(core::MotionFamily family);
QString motionVariantLabel(const core::AnimationProcedure& p);
inline constexpr std::array motionCharacterFamilies{core::MotionFamily::back,
    core::MotionFamily::elastic, core::MotionFamily::bounce, core::MotionFamily::recoil,
    core::MotionFamily::double_hit, core::MotionFamily::hold_snap, core::MotionFamily::glide,
    core::MotionFamily::punch, core::MotionFamily::flutter, core::MotionFamily::staircase,
    core::MotionFamily::stutter, core::MotionFamily::rubber_band, core::MotionFamily::pendulum,
    core::MotionFamily::heartbeat, core::MotionFamily::ratchet, core::MotionFamily::hesitate,
    core::MotionFamily::rewind};
inline constexpr std::array motionEasingFamilies{core::MotionFamily::smooth,
    core::MotionFamily::sharp, core::MotionFamily::exponential};
}  // namespace vecto::ui::windows
