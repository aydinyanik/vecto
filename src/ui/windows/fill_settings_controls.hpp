#pragma once
#include "vecto/core/material_animation.hpp"
#include "component_animation_controls.hpp"
#include "noise_animation_controls.hpp"
#include "canonical_noise_remap_control.hpp"
#include "freeform_gradient_controls.hpp"
#include "fill_curvature_controls.hpp"
#include "fill_thickness_controls.hpp"
#include "property_reset.hpp"
#include "attribute_group_header.hpp"

#include "compact_appearance_color_control.hpp"
#include "gradient_ramp_control.hpp"
#include "gradient_ramp_window_controls.hpp"
#include "gradient_swatch_link_ui.hpp"
#include "gradient_sampling_controls.hpp"
#include "object_reference_picker.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/document.hpp"


#include <functional>
#include <optional>
#include <utility>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtCore/QPoint>
#include <QtWidgets/QPushButton>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class FillSettingsControls final : public QWidget {
 public:
  static void populateMaterialTypes(QComboBox& combo);
  struct Callbacks final {
    std::function<void(core::FillMaterialType)> material_type{};
    std::function<void(core::MappingSpace)> mapping_space{};
    std::function<void(const core::MaterialProperties&)> material_changed{};
    std::function<void(std::optional<core::Uuid>)> sdf_source{};
    // Curvature Fill Source and Occluders list edits (see FillCurvatureControls::Callbacks).
    std::function<void(std::optional<core::Uuid>)> curvature_source{};
    std::function<void(std::optional<core::Uuid>, std::optional<core::Uuid>)> curvature_occluders{};
    std::function<void(std::optional<core::Uuid>)> thickness_source{};
    std::function<QString(const core::Uuid&)> object_name{};
    std::function<std::optional<core::Uuid>(QPoint)> object_at_global{};
    std::function<void(double, core::Color)> add_stop{};
    std::function<void(const core::Uuid&)> delete_stop{};
    std::function<void(const core::Uuid&, double)> move_stop{};
    std::function<void(const core::Uuid&, core::Color)> color_stop{};
    std::function<void(const core::Uuid&, double)> opacity_stop{};
    std::function<void(core::GradientStopArrangement)> arrange{};
    std::function<void(std::vector<core::GradientSample>)> sample{};
    std::function<bool(std::size_t)> cleanup{};
    std::function<void()> show_handles{};
    std::function<bool()> begin_gesture{};
    std::function<void()> finish_gesture{};
    std::function<void()> cancel_gesture{};
    AppearanceColorSampler::Callbacks solid_color{};
    std::function<bool(const std::vector<core::GradientStop>&)> gradient_value{};
    std::function<void(std::optional<core::Uuid>)> pattern_source{};
    // Data Gradient Auto Range of the edited fill at the current frame, if evaluated.
    std::function<std::optional<std::pair<double, double>>(core::DataGradientChannel)> data_range{};
    // Why the edited Data Gradient receives no channels, or empty when it does.
    std::function<QString()> data_hint{};
    // The selected stop's section shape, inside begin_gesture/finish_gesture.
    std::function<void(const core::Uuid&, core::GradientStopInterpolation)> interpolate_stop{};
    std::function<void(const core::Uuid&, double)> midpoint_stop{};
  };

  explicit FillSettingsControls(Callbacks callbacks, QWidget* parent = nullptr);

  using StopAddresses=std::function<std::vector<core::AnimationPropertyAddress>(const core::Uuid&,std::string_view)>;
  CompactAppearanceColorControl* solidColorControl() const;
  void configureAnimation(core::EditorServices& editor, StopAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed);

  // SWATCH-002: gradient swatch badge/Make Unique, stop link marks and swatch drops.
  void configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider fields, StopAddresses addresses,
      std::function<void()> changed, std::function<void(QString)> failed);
  void configureNoiseAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed,std::function<void()> preview);
#include "fill_material_animation_controls.inc"
  void setEntry(const core::AppearanceEntry* entry);
  void configureFreeform(core::EditorServices&, FreeformGradientControls::Target,
      std::function<void()> changed, std::function<void()> preview, std::function<void(QString)> failed);

 private:
  void wire_controls();
  QPushButton* action_button(QString text, QString tooltip);
  vecto::ui::ScrubbableDoubleSpinBox* scrub_field(
      QWidget* parent, double low, double high, int decimals);
  vecto::ui::ScrubbableDoubleSpinBox* percentage_field(QString prefix);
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
  void arrange(core::GradientStopArrangement action);
  void select_stop(const core::Uuid& id);
  void update_selected_details();

  Callbacks callbacks_;
  std::function<void()> opacity_refresh_;
  QComboBox *type_{}, *mapping_{}, *spread_{}, *interpolation_{}, *sdf_pivot_{}, *sdf_scale_mode_{};
  QToolButton* longest_hue_route_{};
  QWidget* interpolation_row_{};
  QFrame *gradient_card_{}, *stop_details_{}, *noise_card_{};
  QLabel *key_count_{}, *stop_title_{}, *warning_{};
  QPushButton *even_{}, *reverse_{}, *double_{}, *delete_stop_{};
  GradientSamplingControls* sampling_{};
  vecto::ui::ScrubbableDoubleSpinBox *sdf_distance_{},
      *sdf_offset_x_{}, *sdf_offset_y_{}, *sdf_pivot_x_{}, *sdf_pivot_y_{},
      *sdf_rotation_{}, *sdf_scale_x_{}, *sdf_scale_y_{};
  GradientRampControl* ramp_{};
  QHBoxLayout* gradient_actions_{};
  SwatchLinkBadge* gradient_link_{};
  ObjectReferencePicker* sdf_source_{};
  FillCurvatureControls* curvature_{};
  FillThicknessControls* thickness_{};
  // Pattern paint (docs/features/patterns.md section 5).
  ObjectReferencePicker* pattern_source_{};
  QLabel* gradient_title_{};
  QComboBox* pattern_mapping_{};
  vecto::ui::ScrubbableDoubleSpinBox *pattern_offset_x_{}, *pattern_offset_y_{}, *pattern_scale_{}, *pattern_rotation_{};
  QWidget *pattern_source_label_{}, *pattern_mapping_label_{}, *pattern_offset_row_{}, *pattern_offset_label_{},
      *pattern_scale_label_{}, *pattern_rotation_label_{};
  CompactAppearanceColorControl *solid_color_{}, *stop_color_{};
  vecto::ui::ScrubbableDoubleSpinBox *opacity_{}, *location_{}, *midpoint_{};
  QComboBox* stop_interpolation_{};
  NoiseSettingsControl* noise_settings_{};
  CanonicalNoiseRemapControl* noise_remap_{};
  FreeformGradientControls* freeform_{};
  std::function<std::vector<core::ScalarNoiseSettings>()> noise_values_;
  // True when an edited noise's owner is inside a Pattern (Seamless applies).
  std::function<bool()> noise_in_pattern_;
  std::function<void()> bind_noise_;
  void ensure_noise_settings();
  QWidget *mapping_label_{}, *spread_label_{}, *interpolation_label_{},
      *sdf_source_label_{}, *sdf_distance_label_{}, *sdf_pivot_label_{},
      *sdf_pivot_offset_label_{}, *sdf_offset_label_{}, *sdf_rotation_label_{},
      *sdf_scale_label_{}, *sdf_scale_mode_label_{}, *sdf_offset_row_{},
      *sdf_pivot_offset_row_{}, *sdf_scale_row_{};
  QWidget* solid_color_label_{};
  QHBoxLayout *stop_heading_{}, *stop_values_{}, *stop_shape_{};
  std::vector<AnimationKeyButton*> animation_keys_;
  QFormLayout* material_form_{};
  QFormLayout* mapping_form_{};
  AuthoredControlBindings material_controls_;
  QWidget *type_label_{};
  GradientRampWindowControls* ramp_window_{};
  // Data Gradient (fluid speed, foam...): channel and the values spanning the ramp.
  QComboBox* data_channel_{};
  ui::ScrubbableDoubleSpinBox *data_low_{}, *data_high_{};
  QPushButton* data_auto_{};
  QWidget *data_channel_label_{}, *data_low_label_{}, *data_high_label_{};
  MixedStateCheckBox* index_reverse_{};
  std::function<void()> material_refresh_;
  core::Uuid selected_stop_;
  std::vector<core::GradientStop> current_stops_;
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
