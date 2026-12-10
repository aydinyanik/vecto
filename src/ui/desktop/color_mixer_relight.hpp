#pragma once
// The Color Mixer's Relight bar (docs/features/color-mixer.md section 7): a
// floating canvas bar like the Paint quick settings. It previews a whole-mixer
// lighting change live; Apply keeps it, Save as New keeps the original and saves
// the relit copy, Cancel or Escape restores the mixer.
#include "vecto/application/color_mixer.hpp"

#include <QtWidgets/QFrame>

#include <functional>

namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows { class CompactAppearanceColorControl; }

namespace vecto_desktop {

class ColorMixerRelightBar final : public QFrame {
 public:
  struct Callbacks final {
    std::function<void(const vecto::application::ColorMixerRelight&)> preview;
    std::function<void()> apply;
    std::function<void()> save_new;
    std::function<void()> cancel;
  };
  ColorMixerRelightBar(Callbacks callbacks, QWidget* parent);
  // Starts from neutral settings; the owner shows and places the bar.
  void reset();
  [[nodiscard]] vecto::application::ColorMixerRelight settings() const;

 protected:
  void keyPressEvent(QKeyEvent* event) override;

 private:
  void changed();
  Callbacks callbacks_;
  vecto::ui::ScrubbableDoubleSpinBox *temperature_{}, *exposure_{}, *saturation_{}, *light_strength_{};
  vecto::ui::windows::CompactAppearanceColorControl* light_{};
  vecto::core::Color light_start_{}, light_color_{vecto::application::ColorMixerRelight{}.light};
  double light_strength_start_{};
};

}  // namespace vecto_desktop
