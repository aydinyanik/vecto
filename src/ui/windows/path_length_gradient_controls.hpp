#pragma once
#include "component_animation_controls.hpp"
#include "property_reset.hpp"

#include "compact_appearance_color_control.hpp"
#include "gradient_ramp_control.hpp"
#include "gradient_ramp_window_controls.hpp"
#include "gradient_swatch_link_ui.hpp"
#include "gradient_sampling_controls.hpp"
#include "noise_animation_controls.hpp"
#include "canonical_noise_remap_control.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/document.hpp"


#include <functional>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class PathLengthGradientControls final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(double, core::Color)> add_stop;
    std::function<void(core::Uuid)> delete_stop;
    std::function<void(core::Uuid, double)> move_stop;
    std::function<void(core::Uuid, core::Color)> set_stop_color;
    std::function<void(core::Uuid, double)> set_stop_opacity;
    std::function<void(core::GradientStopArrangement)> arrange;
    std::function<void(core::GradientExtendMode)> spread;
    std::function<void(std::vector<core::GradientSample>)> sample;
    std::function<bool(std::size_t)> cleanup;
    std::function<bool()> begin_gesture;
    std::function<void()> finish_gesture;
    std::function<void()> cancel_gesture;
    std::function<bool(const std::vector<core::GradientStop>&)> gradient_value;
    std::function<void(bool)> reverse;
    std::function<void(const core::MaterialProperties&)> parameters;
    // The selected stop's section shape, inside begin_gesture/finish_gesture.
    std::function<void(core::Uuid, core::GradientStopInterpolation)> set_stop_interpolation;
    std::function<void(core::Uuid, double)> set_stop_midpoint;
  };

  explicit PathLengthGradientControls(Callbacks callbacks, QWidget* parent = nullptr);

  using StopAddresses=std::function<std::vector<core::AnimationPropertyAddress>(const core::Uuid&,std::string_view)>;
  // SWATCH-002: gradient swatch badge/Make Unique, stop link marks and swatch drops.
  void configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider fields, StopAddresses addresses,
      std::function<void()> changed, std::function<void(QString)> failed);
  void configureAnimation(core::EditorServices& editor,StopAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed);

  using MaterialAddresses=std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)>;
  void configureNoiseAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed,std::function<void()> preview);
  void configureMaterialAnimation(core::EditorServices& editor,MaterialAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed);

  void setEntry(const core::AppearanceEntry* entry, bool eligible);

 private:
  template <typename Preview>
  void wire_live(vecto::ui::ScrubbableDoubleSpinBox* field, Preview preview) {
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
        [this, preview](double value) {
          if (refreshing_) return;
          if (callbacks_.begin_gesture && !callbacks_.begin_gesture()) return;
          preview(value);
        });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] {
      if (callbacks_.finish_gesture) callbacks_.finish_gesture();
    });
    field->setEditingCanceledCallback([this] {
      if (callbacks_.cancel_gesture) callbacks_.cancel_gesture();
    });
  }
  void select_stop(const core::Uuid& id);
  void update_details();

  Callbacks callbacks_;
  std::function<void()> opacity_refresh_;
  GradientRampControl* ramp_{};
  QHBoxLayout* actions_{};
  SwatchLinkBadge* link_{};
  QComboBox* spread_{};
  QComboBox* interpolation_{};  // CPANEL-004
  QToolButton* longest_hue_route_{};
  QComboBox* mapping_{};
  QWidget *mapping_row_{}, *noise_area_{};
  NoiseSettingsControl* noise_settings_{};
  CanonicalNoiseRemapControl* noise_remap_{};
  std::function<std::vector<core::ScalarNoiseSettings>()> noise_values_;
  std::function<void()> bind_noise_;
  void ensure_noise_settings();
  GradientSamplingControls* sampling_{};
  CompactAppearanceColorControl* color_{};
  vecto::ui::ScrubbableDoubleSpinBox *position_{}, *opacity_{}, *midpoint_{};
  QComboBox* interpolation_stop_{};
  QPushButton *double_{}, *remove_{};
  QFrame* details_{};
  QLabel* warning_{};
  std::vector<core::GradientStop> stops_;
  QHBoxLayout *color_row_{}, *values_row_{}, *shape_row_{};
  std::vector<AnimationKeyButton*> animation_keys_;
  QFormLayout* material_form_{};
  MixedStateCheckBox* reverse_{};
  GradientRampWindowControls* ramp_window_{};
  AuthoredControlBindings material_controls_;
  std::function<void()> material_refresh_;
  core::Uuid selected_;
  bool eligible_{}, refreshing_{};
};

}  // namespace vecto::ui::windows
