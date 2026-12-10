#include "motion_preset_catalog.hpp"

namespace vecto::ui::windows {

QString motionPresetLabel(core::MotionFamily family) {
  static const QStringList names{QStringLiteral("Gentle"), QStringLiteral("Smooth"),
      QStringLiteral("Strong"), QStringLiteral("Sharp"), QStringLiteral("Extra Sharp"),
      QStringLiteral("Heavy"), QStringLiteral("Circular"), QStringLiteral("Overshoot"),
      QStringLiteral("Spring"), QStringLiteral("Bounce"), QStringLiteral("Recoil"),
      QStringLiteral("Double Hit"), QStringLiteral("Hold / Snap"), QStringLiteral("Glide"),
      QStringLiteral("Punch"), QStringLiteral("Flutter"), QStringLiteral("Staircase"),
      QStringLiteral("Stutter"), QStringLiteral("Rubber Band"), QStringLiteral("Pendulum"),
      QStringLiteral("Heartbeat"), QStringLiteral("Ratchet"), QStringLiteral("Hesitate"),
      QStringLiteral("Rewind")};
  return names.value(static_cast<int>(family));
}

QString motionVariantLabel(const core::AnimationProcedure& p) {
  if (p.direction == core::MotionDirection::out_in) return QStringLiteral("Fast/Fast");
  if (p.family == core::MotionFamily::smooth && p.direction == core::MotionDirection::in_out)
    return QStringLiteral("Slow/Slow");
  if (p.direction == core::MotionDirection::in_out) return QStringLiteral("Balanced");
  const bool launch = p.direction == core::MotionDirection::in;
  switch (p.family) {
    case core::MotionFamily::back: return launch ? QStringLiteral("Pull back first") : QStringLiteral("Go past target");
    case core::MotionFamily::elastic: return launch ? QStringLiteral("Spring into motion") : QStringLiteral("Spring to rest");
    case core::MotionFamily::bounce: return launch ? QStringLiteral("Bounce into motion") : QStringLiteral("Bounce to rest");
    case core::MotionFamily::recoil: return launch ? QStringLiteral("Wind up & launch") : QStringLiteral("Arrive & recoil");
    case core::MotionFamily::double_hit: return launch ? QStringLiteral("Two launch accents") : QStringLiteral("Two arrival hits");
    case core::MotionFamily::hold_snap: return launch ? QStringLiteral("Hold then snap") : QStringLiteral("Snap then hold");
    case core::MotionFamily::glide: return launch ? QStringLiteral("Gather speed") : QStringLiteral("Coast to rest");
    case core::MotionFamily::punch: return launch ? QStringLiteral("Punch launch") : QStringLiteral("Punch arrival");
    case core::MotionFamily::flutter: return launch ? QStringLiteral("Flutter launch") : QStringLiteral("Flutter to rest");
    case core::MotionFamily::staircase: return launch ? QStringLiteral("Growing steps") : QStringLiteral("Shrinking steps");
    case core::MotionFamily::stutter: return launch ? QStringLiteral("Stutter launch") : QStringLiteral("Stutter to rest");
    case core::MotionFamily::rubber_band: return launch ? QStringLiteral("Pull & release") : QStringLiteral("Stretch & settle");
    case core::MotionFamily::pendulum: return launch ? QStringLiteral("Swing into motion") : QStringLiteral("Swing to rest");
    case core::MotionFamily::heartbeat: return launch ? QStringLiteral("Pulse & launch") : QStringLiteral("Pulse & settle");
    case core::MotionFamily::ratchet: return launch ? QStringLiteral("Ratchet launch") : QStringLiteral("Ratchet to rest");
    case core::MotionFamily::hesitate: return launch ? QStringLiteral("Pause & launch") : QStringLiteral("Pause & arrive");
    case core::MotionFamily::rewind: return launch ? QStringLiteral("False start") : QStringLiteral("False finish");
    default: return launch ? QStringLiteral("Slow → Fast") : QStringLiteral("Fast → Slow");
  }
}

}  // namespace vecto::ui::windows
