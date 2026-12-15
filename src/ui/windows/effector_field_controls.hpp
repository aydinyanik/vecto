#pragma once
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/text_effector.hpp"

#include "effector_field_property_defaults.hpp"
#include "property_reset.hpp"
#include "property_layout.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/node_profile_animation.hpp"

#include "vecto/core/editor_types.hpp"
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include "ui_icons.hpp"
#include "mixed_value_widgets.hpp"
#include "spline_profile_editor.hpp"
#include "node_profile_tabs.hpp"
#include "node_noise_controls.hpp"
#include "sound_audio_controls.hpp"
#include "slice001_controls.hpp"
#include "effector_field_creation_catalog.hpp"
#include "selection_set_field_controls.hpp"
#include "paint_field_controls.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"
#include "compact_appearance_color_control.hpp"
#include "font_family_popup.hpp"
#include "typography_dropdown.hpp"

#include <QtCore/QSignalBlocker>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QScrollArea>
#include <QtCore/QString>
#include <QtCore/QStringLiteral>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class EffectorFieldPropertyControls final : public QScrollArea {
 public:
  enum class Mode { effector, field };
  enum class Page { object, remap };
  EffectorFieldPropertyControls(vecto::core::EditorServices& editor, Mode mode,
                                std::function<void()> committed,
                                std::function<void()> preview,
                                std::function<void(QString)> failed,
                                QWidget* parent = nullptr,
                                Page page = Page::object);

  void refresh();

 private:
  template<class Builder>
  void add_section(QVBoxLayout& outer, QString title, Builder builder, bool collapsible = false) {
    auto* group = new QWidget;
    auto* form = new QFormLayout(group);
    form->setContentsMargins(8, 12, 8, 8); form->setHorizontalSpacing(8); form->setVerticalSpacing(6);
    builder(*form);
    if (collapsible) {
      const auto key = title.toStdString();
      auto* section = new CollapsibleAttributeSection(title, group);
      section->setExpanded(expanded_sections_[key]);
      connect(section->findChild<QToolButton*>("attributeSectionHeader"), &QToolButton::toggled,
          section, [this, key](bool expanded) { expanded_sections_[key] = expanded; });
      outer.addWidget(section);
    } else {
      outer.addWidget(new AttributeGroupTitle(title));
      outer.addWidget(group);
    }
  }
  bool choice_or_mixed(std::string_view id, std::string_view choice);
  bool enabled_or_mixed(std::string_view id);
  void add_sound_panels(QVBoxLayout& outer, QWidget* page, const core::Uuid& owner);
  void replace_page(QWidget* page);
  std::optional<vecto::core::PropertyValue> value(std::string_view id) const;
  bool animatable(std::string_view id) const;
  QWidget* property_label(QString label,QWidget* field,std::string_view id,QWidget* parent);
  void apply(std::string_view id, vecto::core::PropertyValue value);
  struct NumberSpec final {
    double minimum{-1'000'000.0};
    double maximum{1'000'000.0};
    double default_value{};
    double step{0.1};
    int decimals{3};
    bool integral{};
  };
#include "time_field_controls.inc"
  std::optional<vecto::core::PropertyValue> default_value(std::string_view id) const;
  NumberSpec number_spec(std::string_view id, double scale) const;
  bool stream_number(std::string_view id, double value);
  void commit_number();
  void cancel_number();
  vecto::ui::NumericField* make_number(QString label, std::string_view id,
                                        double scale, QString suffix, QWidget* parent);
  QWidget* add_number(QFormLayout& form, QString label, std::string_view id,
                  double scale = 1.0, QString suffix = {});
  QWidget* add_number_pair(QFormLayout& form, QString group, std::string_view x,
                       std::string_view y, double scale = 1.0, QString suffix = {});
  // X | Y | Z on one row; Tab walks X, Y, Z before leaving the row.
  QWidget* add_number_axes(QFormLayout& form, QString group, std::string_view x,
                           std::string_view y, std::string_view z, double scale = 1.0,
                           QString suffix = {});
  struct NumberRow final { QString label; std::string_view id; double scale{1.0}; QString suffix{}; };
  // Two related properties share one row; each keeps its own label, key and reset.
  QWidget* add_numbers(QFormLayout& form, const NumberRow& first, const NumberRow& second);
  void add_group(QFormLayout& form, QString title);
  // A low-frequency group folded inside `form`; its rows go into the returned form.
  QFormLayout& add_fold(QFormLayout& form, QString title);
  void bind_choice_reset(QWidget* field, std::string_view id);
  QWidget* add_check(QFormLayout& form, QString label, std::string_view id);
  QComboBox* add_combo(QFormLayout& form, QString label, std::string_view id,
                 const std::vector<std::pair<const char*, const char*>>& options);
  void add_reference(QFormLayout& form, QString label, std::string_view id);
  #include "effector_field_noise_controls.inc"
  void add_output_attributes(QFormLayout& form);
#include "sound_effector_controls.inc"
#include "effector_transform_controls.inc"
  void build_effector(QFormLayout& form, const vecto::core::Uuid& id);
  void build_field(QFormLayout& form, const vecto::core::Uuid& id);
  void build_object_field(QFormLayout& form, const vecto::core::FieldIntent& field);
  void build_curvature_field(QFormLayout& form);
  void build_growth_field(QFormLayout& form);
  // Data Source Field (data_source_field_controls.cpp): Source, Column Title and the row
  // settings on the Field tab; Remap, Input and Output ranges and Clamp on the Remap tab.
  void build_data_source_field(QFormLayout& form, const vecto::core::FieldIntent& field);
  void build_data_source_remap(QFormLayout& form);
  void add_profile_editor(QVBoxLayout& outer, vecto::core::Uuid owner, QString label,
                          std::string profile_key,
                          const std::vector<vecto::core::SplineProfilePoint>& profile,
                          double minimum_value, double maximum_value);

#include "text_effector_controls.inc"
  vecto::core::EditorServices& editor_; Mode mode_; Page page_;
  SoundAudioControls* audio_controls_{};
  NodeProfileTabs* sound_curves_{};
  InspectorRefresh refresh_;
  std::unordered_map<std::string, bool> expanded_sections_;
  std::function<void()> committed_;
  std::function<void()> preview_; std::function<void(QString)> failed_;
  std::unordered_map<std::string, std::vector<vecto::core::Uuid>> profile_selections_;
  AuthoredControlBindings profile_keys_;
  std::optional<vecto::core::Uuid> displayed_primary_;
  int pending_vertical_scroll_{};
  int pending_horizontal_scroll_{};
  EditGesture numeric_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const vecto::core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        committed_();
      }};
  InspectorRowFactory rows_{editor_, refresh_, numeric_edit_,
      {.number_row = QStringLiteral("EffectorFieldScrub_"), .number_field = {}, .check = {}, .choice = {},
       .label = {}, .stream = mode_ == Mode::effector ? "Effector Attributes" : "Field Attributes",
       .color = {}, .edit = "Set Properties", .reset = "Set Properties", .center_checks = false,
       .caption_names = true, .commit_before_key = true},
      [this](std::string_view id) { return default_value(id); },
      [this] { committed_(); }, [this] { preview_(); },
      [this](QString message) { failed_(std::move(message)); }};
  // The summary of `id`, or an empty one when no selected owner carries it.
  vecto::core::PropertyDescriptor descriptor(std::string_view id) const;
  // Time Fields convert per document rate; placement rows keep this page's spec.
  static bool legacy_number(std::string_view id);
};

}  // namespace vecto::ui::windows

#include "effector_assignment_controls.hpp"
