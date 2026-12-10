#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/object_output.hpp"
#include "../numeric_field.hpp"
#include "mixed_value_widgets.hpp"
#include "component_animation_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "generate_property_defaults.hpp"
#include "image_trace_output.hpp"
#include "growth_control_details.hpp"
#include "property_reset.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"
#include "edit_gesture.hpp"
#include "node_profile_tabs.hpp"
#include "node_noise_controls.hpp"
#include "object_reference_picker.hpp"
#include "particle_authoring_controls.hpp"
#include "attribute_group_header.hpp"
#include "collapsible_attribute_section.hpp"
#include "generate_inspector_layout.hpp"
#include "slice001_controls.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSlider>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::ui::windows {

class GenerateControls final : public QScrollArea {
 public:
  GenerateControls(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void()> preview, std::function<void(QString)> failed,
                   QWidget* parent = nullptr);

  void set_output_page(bool output);
  void set_fluid_page(bool fluid);
  void set_object_picker(std::function<std::optional<core::Uuid>(QPoint)> picker);
  void set_image_trace_preview_changed(std::function<void(bool)> changed);

  void refresh();

 private:
#include "generate_profile_controls.inc"
#include "generate_trail_controls.inc"
#include "circle_packing_controls.inc"
#include "generate_image_trace_preview.inc"
  bool output_page_{};
  bool fluid_page_{};
  InspectorRefresh refresh_;
  // A placed form row: one control, or a related pair whose members hide independently.
  struct PlacedRow {
    QFormLayout* form{}; int row{}; std::string first, second;
    QWidget* first_widget{}; QWidget* second_widget{};
  };
  // A group title or fold over placed rows [begin, end); it hides with its rows.
  struct PlacedGroup { QFormLayout* form{}; int row{}; std::size_t begin{}, end{}; };
  std::vector<PlacedRow> placed_rows_;
  std::vector<PlacedGroup> placed_groups_;
  // Fold state survives a structural rebuild; ordinary refresh never rebuilds.
  std::vector<std::pair<QString, bool>> folds_;
  // Groups and pairs from generate_inspector_layout.hpp (generate_controls.cpp).
  void build_sectioned_controls(const GenerateInspectorLayout& layout,
                                const std::vector<core::PropertyDescriptor>& descriptors, bool trim);
  void place_row(const core::PropertyDescriptor* first, const core::PropertyDescriptor* second);
  void place_pair(const core::PropertyDescriptor& first, const core::PropertyDescriptor& second);
  // Applies `shown` (nullopt: not governed) to placed rows and their pair members.
  void apply_row_visibility(const std::function<std::optional<bool>(std::string_view)>& shown);
  void refresh_groups();
#include "generate_noise_controls.inc"
  static int slider_value(const QSlider& slider, double value);
  void refresh_growth_output_state(const std::vector<core::PropertyDescriptor>& descriptors);
  void add_section(const QString& text, const QString& name);
  // Speed Lines: shared collapsible groups with paired rows (generate_speed_lines_controls.cpp).
  struct SpeedLinesRow {
    QFormLayout* form{}; int row{}; std::string first, second;
    QWidget* first_widget{}; QWidget* second_widget{};
  };
  std::vector<SpeedLinesRow> speed_lines_rows_;
  void add_speed_lines_presets();
  void build_speed_lines_controls(const std::vector<core::PropertyDescriptor>& descriptors);
  void refresh_speed_lines_visibility(const std::vector<core::PropertyDescriptor>& descriptors);
  static bool hide_speed_lines_property(std::string_view id, const std::vector<core::PropertyDescriptor>& descriptors);
  std::optional<core::GenerateModifierKind> selected_kind() const;
  // Whether the fluid page edits at least one Granular tag.
  bool selected_granular() const;
  // FLIP Fluid / Granular page: shared groups with paired rows (generate_fluid_controls.cpp).
  void build_fluid_controls(const std::vector<core::PropertyDescriptor>& descriptors);
  // Halftone glyph marks (generate_halftone_controls.cpp): Character Set, font,
  // the Shape Set list and visibility of rows that apply to the current Shape.
  bool add_halftone_control(const core::PropertyDescriptor& descriptor);
  void add_halftone_font_switches(const core::PropertyDescriptor& descriptor,
                                  const std::function<void(const QString&)>& commit);
  // The Font Family row while it waits for the weight list and Italic button.
  QHBoxLayout* halftone_font_fields_{};
  void add_halftone_shapes();
  void refresh_halftone_visibility(const std::vector<core::PropertyDescriptor>& descriptors);
  // Shape Set entries of the inspected generators; a change rebuilds the list.
  std::vector<std::string> halftone_structure() const;

  void decorate(QWidget* field, const core::PropertyDescriptor& descriptor);

  void add_offset_slider(const core::PropertyDescriptor& descriptor);

  void restore_scroll(std::pair<int, int> scroll);

  void finish(const core::ActionResult& result);

  void finish_number_edit();
  void cancel_number_edit();

  AuthoredControlBinding trim_binding(const core::PropertyDescriptor& descriptor);

#include "generate_color_controls.inc"

  void add_control(const core::PropertyDescriptor& descriptor);

  core::EditorServices& editor_;
  static bool halftone_reference(std::string_view id);
  static void refresh_reference(ObjectReferencePicker& field, const core::PropertyDescriptor& descriptor);
  std::function<std::optional<core::Uuid>(QPoint)> object_at_;
  std::vector<std::shared_ptr<ColorFieldState>> color_fields_;
  std::function<void()> changed_;
  std::function<void()> preview_;
  std::function<void(QString)> failed_;
  QWidget* body_{};
  QFormLayout* form_{};
  QPointer<NodeProfileTabs> trim_tabs_;
  QPointer<ParticleAuthoringControls> particle_roles_;
  NodeNoiseControls* flow_noise_{};
  NodeProfileTabs* flow_noise_remap_{};
  int trim_tab_index_{};
  std::vector<std::pair<QSlider*, QPointer<vecto::ui::ScrubbableDoubleSpinBox>>> offset_sliders_;
  bool eventFilter(QObject* object, QEvent* event) override;
  EditGesture numeric_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }};
  // ColorPickerPopover accesses its own state after commit/cancel returns.
  // The normal changed callback can rebuild this inspector: defer that refresh.
  EditGesture color_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_{editor_, refresh_, numeric_edit_,
      {.number_row = QStringLiteral("GenerateField_"), .number_field = QStringLiteral("Generate_"),
       .check = QStringLiteral("Generate_"), .choice = QStringLiteral("Generate_"), .label = {},
       .stream = "Generate Attributes", .color = "Generate Attributes",
       .edit = "Edit Generate Attribute", .reset = "Reset Generate Attribute"},
      [this](std::string_view id) { return generate_default_value(id, selected_kind(), fluid_page_ && selected_granular()); },
      [this] { changed_(); },
      [this] { refresh_image_trace_statistics(); preview_(); },
      [this](QString message) { failed_(std::move(message)); },
      {.decorate = [this](QWidget* field, const core::PropertyDescriptor& descriptor) { decorate(field, descriptor); },
       .binding = [this](const core::PropertyDescriptor& descriptor) -> std::optional<AuthoredControlBinding> {
         if (descriptor.id.starts_with("trim.")) return trim_binding(descriptor);
         return std::nullopt;
       }}};
};

}  // namespace vecto::ui::windows
