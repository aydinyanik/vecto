#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/stroke_dash_animation.hpp"
#include "vecto/core/stroke_width_animation.hpp"
#include "../numeric_field.hpp"
#include "compact_appearance_color_control.hpp"
#include "collapsible_attribute_section.hpp"
#include "path_length_gradient_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"


#include <functional>
#include <array>
#include <vector>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class StrokeSettingsControls final : public QWidget {
 public:
  static void populateGradientModes(QComboBox& combo);
  using Changed = std::function<void(const core::AppearanceProperties&)>;
  struct Callbacks final {
    Changed changed;
    Changed streamed;
    std::function<void()> finish_gesture;
    std::function<void()> cancel_gesture;
    std::function<void()> expand_stroke;
    std::function<void(bool)> set_gradient_enabled;
    std::function<void(core::PathGradientMode)> set_gradient_mode;
    AppearanceColorSampler::Callbacks color;
    PathLengthGradientControls::Callbacks path_length;
  };

  explicit StrokeSettingsControls(Callbacks callbacks, QWidget* parent = nullptr);

  CompactAppearanceColorControl* solidColorControl() const;
  void configureStrokeAnimation(core::EditorServices& editor,PathLengthGradientControls::MaterialAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed);
#include "stroke_dash_animation_controls.inc"
  void configureWidthAnimation(core::EditorServices& editor,
      std::function<std::vector<core::AppearanceEntrySelection>()> selections,
      std::function<void()> changed,std::function<void(QString)> failed);
  void configureMaterialAnimation(core::EditorServices& editor,PathLengthGradientControls::MaterialAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed);
  void configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider fields,
      PathLengthGradientControls::StopAddresses addresses, std::function<void()> changed,
      std::function<void(QString)> failed);
  void configureAnimation(core::EditorServices& editor,PathLengthGradientControls::StopAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed);
  void configureNoiseAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
      std::function<void()> changed,std::function<void(QString)> failed,std::function<void()> preview);

  void setEntry(const core::AppearanceEntry* entry, bool path_eligible = false);

 private:
  QComboBox* combo(std::initializer_list<const char*> labels);
  vecto::ui::ScrubbableDoubleSpinBox* number(double low, double high, double value);
  void configure_gesture_field(vecto::ui::ScrubbableDoubleSpinBox* field);
  void rebuild_dash_fields(const std::vector<core::StrokeDashPart>& values);
  void emit_change(const core::AppearanceProperties& properties);
  void emit_stream(const core::AppearanceProperties& properties);

  Callbacks callbacks_;
  QGridLayout *material_form_{}, *gradient_form_{}, *stroke_form_{}, *endpoints_form_{},
      *dashes_form_{}, *profile_form_{}, *brush_form_{};
  QComboBox *type_{}, *mode_{}, *alignment_{}, *cap_{}, *join_{};
  QWidget* mode_label_{};
  QWidget* type_label_{};
  QLabel *color_label_{}, *profile_label_{};
  MixedStateCheckBox *use_brush_{}, *fit_endpoints_{};
  AuthoredControlBindings material_controls_,dash_bindings_;
  std::function<void(ui::ScrubbableDoubleSpinBox*,std::size_t)> dash_bind_;
  std::function<void()> dash_refresh_;
  std::function<void()> width_profile_refresh_;
  std::function<void()> material_refresh_;
  std::function<void()> stroke_refresh_;
  CompactAppearanceColorControl* color_{};
  CollapsibleAttributeSection* gradient_section_{};
  PathLengthGradientControls* path_length_{};
  QWidget* dash_group_{};
  QHBoxLayout* dash_layout_{};
  QLabel* dash_count_mixed_{};
  QPushButton *remove_dash_{}, *add_dash_{}, *reset_width_{}, *expand_{}, *remove_brush_{};
  vecto::ui::ScrubbableDoubleSpinBox *width_{}, *miter_{}, *dash_offset_{},
      *pressure_influence_{};
  std::vector<vecto::ui::ScrubbableDoubleSpinBox*> dash_fields_;
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
