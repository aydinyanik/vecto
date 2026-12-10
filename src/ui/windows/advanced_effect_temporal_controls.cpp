#include "advanced_effect_controls.hpp"

namespace vecto::ui::windows {
// Temporal video cleanup: denoising and flicker removal over neighbouring frames.
void AdvancedEffectControls::setup_temporal_cleanup(QVBoxLayout* root) {
  video_denoise_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::video_denoise;},
      [this](QWidget* parent){return new VideoDenoiseEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  deflicker_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::deflicker;},
      [this](QWidget* parent){return new DeflickerEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  nan_cleanup_.install(*root, *this, [](core::EffectType t) { return t == core::EffectType::nan_cleanup; },
      [this](QWidget* parent) {
        return new NanCleanupEffectControls(editor_, selected_, changed_, previewed_, failed_, parent);
      });
}
} // namespace vecto::ui::windows
