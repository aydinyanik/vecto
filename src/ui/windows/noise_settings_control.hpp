#pragma once
#include "property_reset.hpp"

#include "../numeric_field.hpp"
#include "mixed_value_widgets.hpp"
#include "collapsible_attribute_section.hpp"
#include "vecto/core/noise.hpp"

#include <QtCore/QHash>
#include <QtCore/QSignalBlocker>
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

// Compact, intent-agnostic editor for the canonical scalar-noise settings.
// Consumers supply coordinates; callbacks make gesture/history ownership explicit.
class NoiseSettingsControl final : public QWidget {
 public:
  struct Callbacks final {
    std::function<bool()> begin_gesture;
    std::function<void(const core::ScalarNoiseSettings&)> changed;
    std::function<void()> finish_gesture;
    std::function<void()> cancel_gesture;
  };

  explicit NoiseSettingsControl(Callbacks callbacks, QWidget* parent = nullptr, bool allow_curl_flow = true);

  using LeadingFactory=std::function<QWidget*(std::string_view,QWidget*,QWidget*)>;
  void configureLeadingWidgets(const LeadingFactory& factory,std::function<void()> refresh);
  // Graph cards retain the same controls and visibility rules in a narrow,
  // single-column layout. Folding is local presentation state, never an edit.
  void useNodeLayout();
  // Physics turbulence always evolves in the three-dimensional domain.
  void requireW();
  // Brush mappings sample a logical stroke signal, not a spatial object domain.
  void useLogicalDomain();
  // Shows Seamless while an edited owner is inside a Pattern (Fill noise only).
  void setSeamlessAvailable(bool available);
  ui::ScrubbableDoubleSpinBox* wEditor() const;
  ui::ScrubbableDoubleSpinBox* speedEditor() const;
  void setWLeadingWidget(QWidget* widget);
  void setSettings(const core::ScalarNoiseSettings& settings);

  [[nodiscard]] const core::ScalarNoiseSettings& settings() const noexcept;
  [[nodiscard]] bool editingW()const noexcept;
  [[nodiscard]] bool editingSpeed()const noexcept;
  [[nodiscard]] core::ScalarNoiseProperties changedProperties() const;
  template <typename Settings>
  void applyChangedSetting(Settings& n)const {
    const auto* c=changed_control_;
    if(c==w_)n.w=settings_.w;else if(c==use_w_)n.use_w=settings_.use_w;
    else if(c==speed_)n.speed=settings_.speed;
    else if(c==offset_x_)n.offset_x=settings_.offset_x;else if(c==offset_y_)n.offset_y=settings_.offset_y;
    else if(c==scale_x_)n.scale_x=settings_.scale_x;else if(c==scale_y_)n.scale_y=settings_.scale_y;
    else if(c==rotation_)n.rotation=settings_.rotation;
    else if(c==family_)n.family=settings_.family;else if(c==scale_)n.frequency=settings_.frequency;
    else if(c==octaves_)n.octaves=settings_.octaves;else if(c==roughness_)n.roughness=settings_.roughness;
    else if(c==contrast_)n.contrast=settings_.contrast;else if(c==seed_)n.seed=settings_.seed;
    else if(c==output_)n.cellular_output=settings_.cellular_output;else if(c==metric_)n.cellular_metric=settings_.cellular_metric;
    else if(c==minkowski_)n.minkowski_exponent=settings_.minkowski_exponent;else if(c==smoothness_)n.cellular_smoothness=settings_.cellular_smoothness;
    else if(c==gabor_bandwidth_)n.gabor_bandwidth=settings_.gabor_bandwidth;else if(c==gabor_frequency_)n.gabor_frequency=settings_.gabor_frequency;
    else if(c==gabor_anisotropy_)n.gabor_anisotropy=settings_.gabor_anisotropy;else if(c==gabor_angle_)n.gabor_angle=settings_.gabor_angle;
    else if(c==phasor_normalization_)n.phasor_normalization=settings_.phasor_normalization;else if(c==phasor_phase_)n.phasor_phase=settings_.phasor_phase;
    else if(c==box_softness_)n.box_softness=settings_.box_softness;
    else if(c==ripple_spacing_)n.ripple_spacing=settings_.ripple_spacing;else if(c==ripple_damping_)n.ripple_damping=settings_.ripple_damping;
    else if(c==ripple_phase_)n.ripple_phase=settings_.ripple_phase;
    else if(c==spot_density_)n.spot_density=settings_.spot_density;
    else if(c==spot_radius_)n.spot_radius=settings_.spot_radius;else if(c==spot_softness_)n.spot_softness=settings_.spot_softness;
    else if(c==scratch_width_)n.scratch_width=settings_.scratch_width;
    else if(c==scratch_waviness_)n.scratch_waviness=settings_.scratch_waviness;
    else if(c==scratch_density_)n.scratch_density=settings_.scratch_density;
    else if(c==stone_distortion_)n.stone_distortion=settings_.stone_distortion;
    else if(c==wave_frequency_)n.wave_frequency=settings_.wave_frequency;
    else if(c==wave_frequency_variation_)n.wave_frequency_variation=settings_.wave_frequency_variation;
    else if(c==wave_angle_)n.wave_angle=settings_.wave_angle;
    else if(c==wave_angle_variation_)n.wave_angle_variation=settings_.wave_angle_variation;
    else if(c==wave_phase_)n.wave_phase=settings_.wave_phase;
    else if(mapping_&&c==mapping_)n.mapping=settings_.mapping;
    else if(seamless_&&c==seamless_)n.seamless=settings_.seamless;
    if(n.cellular_output==core::ScalarNoiseCellularOutput::distance_to_edge)n.cellular_metric=core::ScalarNoiseCellularMetric::euclidean;
  }
  void setMixedSettings(const std::vector<core::ScalarNoiseSettings>& values);

 private:
  vecto::ui::ScrubbableDoubleSpinBox* number(
      QGridLayout* grid, int row, int column, QString label,
      QString object_name, double low, double high, int decimals,
      double initial);

  QWidget* combo(QGridLayout* grid, int row, int column, QString label,
                 QString object_name, QComboBox*& field);

  void read_controls();

  void refresh_visibility();

  bool begin();
  void emit_changed();
  void commit_combo();
  void preview_number();
  void finish_field_edit();
  void finish_number();
  void cancel_number();

  Callbacks callbacks_;
  bool allow_curl_flow_{true};
  std::function<void()> animation_refresh_;
  core::ScalarNoiseSettings settings_;
  QComboBox *family_{}, *output_{}, *metric_{};
  QComboBox* mapping_{};
  QCheckBox* seamless_{};
  bool seamless_available_{};
  ui::ScrubbableDoubleSpinBox *phasor_normalization_{},*phasor_phase_{},*box_softness_{},
      *ripple_spacing_{},*ripple_damping_{},*ripple_phase_{},
      *spot_density_{},*spot_radius_{},*spot_softness_{},
      *scratch_width_{},*scratch_waviness_{},*scratch_density_{},*stone_distortion_{},*wave_frequency_{},*wave_frequency_variation_{},*wave_angle_{},*wave_angle_variation_{},*wave_phase_{};
  QCheckBox* use_w_{};
  QObject* changed_control_{};
  vecto::ui::ScrubbableDoubleSpinBox* w_{};
  vecto::ui::ScrubbableDoubleSpinBox* speed_{};
  vecto::ui::ScrubbableDoubleSpinBox *offset_x_{}, *offset_y_{}, *scale_x_{}, *scale_y_{}, *rotation_{};
  vecto::ui::ScrubbableDoubleSpinBox* contrast_{};
  vecto::ui::ScrubbableDoubleSpinBox *scale_{}, *octaves_{}, *roughness_{}, *seed_{},
      *minkowski_{}, *smoothness_{}, *gabor_bandwidth_{}, *gabor_frequency_{},
      *gabor_anisotropy_{}, *gabor_angle_{};
  QWidget *output_group_{}, *metric_group_{};
  QHash<QObject*, QWidget*> groups_;
  bool refreshing_{};
  bool gesture_active_{};
  bool committing_mode_{};
};

}  // namespace vecto::ui::windows
