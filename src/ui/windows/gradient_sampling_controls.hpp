#pragma once

#include "gradient_ramp_control.hpp"
#include "gradient_sampler_button.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/appearance.hpp"

#include <utility>
#include <QtCore/QEvent>
#include <QtWidgets/QLabel>
#include <QtCore/QObject>
#include <QtWidgets/QSlider>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

// Appearances and FX share sampling, ramp placement and topology cleanup gestures.
// The editor owns the retained samples and resulting stop identities.
class GradientSamplingControls final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(std::vector<core::GradientSample>)> sample;
    std::function<bool(std::size_t)> cleanup;
    std::function<bool()> begin;
    std::function<void()> finish;
    std::function<void()> cancel;
  };

  GradientSamplingControls(GradientRampControl* ramp, Callbacks callbacks, QWidget* parent);

  void setEntry(const core::AppearanceEntry* entry, bool path, bool eligible = true);
  void setEffect(const core::EffectEntry* effect, bool eligible = true);
  void cancelSampling() { sampler_->cancelSampling(); }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void finish();
  void setSampling(const core::SampledGradientIntent* sampling, bool eligible);
  Callbacks callbacks_;
  std::optional<core::AppearanceEntry> entry_;
  std::optional<core::EffectEntry> effect_;
  GradientSamplerButton* sampler_{};
  QWidget* cleanup_{};
  QLabel* label_{};
  QSlider* slider_{};
  int count_{};
  bool gesture_{};
};

}  // namespace vecto::ui::windows
