#pragma once
// API-042 (docs/slices/API-042-bones-setup-poses.md): the desktop's rig session state (Setup Mode, Mirror Bones,
// Mirror Posing, Mirror Bones settings) set explicitly for one automation edit and restored afterwards. Setup Mode is
// entered and left through the desktop's own toggle, so leaving recaptures the bindings over Bones the edit changed.
#include "vecto/core/automation_bones.hpp"
#include "vecto/core/drawing_layer_commands.hpp"

namespace vecto::core {

class AutomationRigSession final {
 public:
  AutomationRigSession(DrawingLayerCommands& rig, const BoneSessionFlags& flags)
      : rig_(rig), setup_(rig.rig_setup_mode()), mirror_bones_(rig.rig_mirror_bones()),
        mirror_posing_(rig.rig_mirror_posing()), settings_(rig.rig_mirror_settings()) {
    rig.set_rig_mirror_bones(flags.mirror_bones);
    rig.set_rig_mirror_posing(flags.mirror_posing);
    if (flags.mirror_settings) rig.set_rig_mirror_settings(*flags.mirror_settings);
  }
  AutomationRigSession(const AutomationRigSession&) = delete;
  AutomationRigSession& operator=(const AutomationRigSession&) = delete;
  ~AutomationRigSession() {
    rig_.set_rig_mirror_bones(mirror_bones_);
    rig_.set_rig_mirror_posing(mirror_posing_);
    rig_.set_rig_mirror_settings(settings_);
  }
  // Whether the desktop was in Setup Mode when the edit started.
  [[nodiscard]] bool desktop_setup() const noexcept { return setup_; }
  ActionResult enter_setup() { return rig_.rig_setup_mode() ? ActionResult{true, {}} : rig_.set_rig_setup_mode(true); }
  // Returns Setup Mode to the desktop's state (commands such as rig presets turn it on themselves). Leaving recaptures
  // the bindings over edited Bones as an undo step, and ends a fitted template's joint guide (its bind offer is a
  // desktop dialog; scripts bind explicitly).
  ActionResult restore_setup() {
    if (rig_.rig_setup_mode() == setup_) return {true, {}};
    auto result = rig_.set_rig_setup_mode(setup_);
    if (result.ok && !setup_) rig_.end_rig_guide();
    return result;
  }

 private:
  DrawingLayerCommands& rig_;
  bool setup_, mirror_bones_, mirror_posing_;
  RigMirrorSettings settings_;
};

}  // namespace vecto::core
