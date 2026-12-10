#pragma once
#include "mask_labels.hpp"
#include "edit_gesture.hpp"
#include "effect_menu.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include "menu_button.hpp"

#include "vecto/core/editor_types.hpp"
#include "appearance_color_edit_session.hpp"
#include "appearance_rows_list.hpp"
#include "advanced_effect_controls.hpp"
#include "blend_mode_popup.hpp"
#include "fill_settings_controls.hpp"
#include "stroke_settings_controls.hpp"
#include "color_picker_animation_bindings.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "ui_theme.hpp"


#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidgetItem>
#include <QtCore/QPoint>
#include <QtCore/QPointer>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtCore/QString>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class AudioFxControls;
class AttributeTabs;

// Shared Appearance editor used by both the anchored popover and pinned panel;
// no widget/disclosure state enters Document.
class Slice005Controls final : public QWidget {
  public:
  static const core::ObjectAppearanceIntent* editable_appearance(const core::Document& document, const core::Uuid& owner);
  static const core::ObjectAppearanceIntent* editable_vector_appearance(const core::Document& document, const core::Uuid& owner);
  std::vector<core::AppearanceEntrySelection> brushSelections() const;
  using GradientSampleRequest = std::function<void(
      const core::AppearanceEntrySelection&, int)>;
  using ObjectReferenceLookup =
      std::function<std::optional<core::Uuid>(QPoint)>;
  using EntrySelectionChanged =
      std::function<void(std::optional<core::AppearanceEntrySelection>)>;
  Slice005Controls(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void()> previewed,
                   std::function<void(QString)> failed,
                   GradientSampleRequest gradient_sample = {},
                   ObjectReferenceLookup object_reference_lookup = {},
                   QWidget* parent = nullptr, bool scroll_contents = true,
                    const std::function<void(const QString&)>& progress = {}, bool audio_mode = false);

#include "slice005_inspection.inc"

  void select_kind(core::AppearanceEntryKind kind);

  void refresh_effect_selection(const std::vector<core::EffectSelection>& effects);
  // Reuse the inspector's compatible FX selection for canvas-local authored controls.
  std::vector<core::EffectSelection> selected_effects_of_type(core::EffectType type) const;

  void refresh();

 private:
   bool audio_mode_{};
   AudioFxControls* audio_parameters_{};
   void setup_audio_mode(QVBoxLayout* root);
   void setup_add_mask_button(QHBoxLayout* layout);
   void add_selected_mask();
   void refresh_audio_mode();
   void inspect_audio_row(QListWidgetItem* row);
  void resize_rows_to_contents();

  std::optional<core::Uuid> primary_owner() const;

  void append_entries(const core::AppearanceTarget& target,
                      const std::vector<core::AppearanceEntry>& entries,
                      const QString& prefix, std::optional<core::Uuid> tag);

#include "slice005_effect_rows.inc"

  std::optional<core::AppearanceEntrySelection> selected_entry() const;

  std::vector<core::AppearanceEntrySelection> selected_entries() const;

  std::optional<core::Uuid> selected_tag() const;

  void select_row(QListWidgetItem* row);

  void set_edit_enabled(bool enabled);

  void add_entry(core::AppearanceEntryKind kind);
  // Anchors / Handles / Lines subtabs of a part-aware generator (core::generate_appearance_parts).
  void setup_part_tabs();
  void refresh_part_tabs(const std::optional<core::Uuid>& owner, bool listed_chain);

#include "slice005_effect_add.inc"

  void open_shadow_picker();
  // Built on first open: most sessions never open the effect color picker.
  ColorPickerPopover& shadow_picker();

  void restore_shadow_picker_owner();

  bool begin_shadow_color_edit();

  void preview_shadow_color(core::Color color, bool rgb_only=false);

  void commit_shadow_color_edit();

  void cancel_shadow_color_edit();

  void settle_parameter_gesture_after_selection_change();
#include "slice005_color_exposure.inc"

  void finish_parameter_gesture();
  void cancel_parameter_gesture();
  // Opens the shared parameter gesture unless another transaction is already
  // open (whose edits then join it without this panel owning it).
  bool begin_parameter_gesture(const char* label);

  void edit_selected_effect(const core::EffectProperties& properties);

  void stream_selected_effect(const core::EffectProperties& properties);

#include "appearance_parameter_edit_controls.inc"

#include "slice005_row_commands.inc"

  void complete(const core::ActionResult& result);
  void fail(QString message);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void()> previewed_;
  std::function<void(QString)> failed_;
  GradientSampleRequest gradient_sample_;
  ObjectReferenceLookup object_reference_lookup_;
  EntrySelectionChanged entry_selection_changed_;
  AppearanceRowsList* rows_{};
  QWidget *stack_controls_{}, *parameters_{}, *common_controls_{};
  QWidget* stroke_common_controls_{};
  QWidget *compositing_group_{}, *fx_settings_group_{};
  QLabel *compositing_title_{}, *fx_settings_title_{};
  QScrollArea* compositing_page_{};
  QHBoxLayout* common_layout_{};
  QGridLayout* effect_parameter_layout_{};
  std::optional<core::Uuid> style_scope_;
  std::function<void(core::Uuid)> inspect_requested_;
  bool host_effect_inspector_{true};
  std::optional<core::AppearanceEntrySelection> current_entry_;
  std::optional<core::EffectSelection> current_effect_;
  std::vector<AnimationKeyButton*> effect_keys_;
  AnimationKeyButton *enabled_key_{}, *opacity_key_{}, *overprint_key_{};
  QPushButton *add_fill_{}, *add_stroke_{};
  // The selected part's Base entries list, and Add Fill/Stroke tag new ones with it.
  AttributeTabs* part_tabs_{};
  std::optional<core::AppearancePart> part_scope_;
  QToolButton* add_fx_{};
  QPushButton *add_style_{}, *unique_{};
  QPushButton* add_mask_{};
  // "Appearance", or the inspected Rasterize node's name while its own fills list.
  QLabel* stack_heading_{};
  QCheckBox* enabled_{};
  QCheckBox* overprint_{};  // Print overprint of the selected Fill/Stroke.
  QWidget* overprint_row_{};
  BlendModeButton* appearance_blend_{};
  // Fill and Stroke settings build when an entry of their kind is first shown,
  // or earlier in idle time, at their slots in the parameter layout.
  FillSettingsControls& fill_settings();
  StrokeSettingsControls& stroke_settings();
  AppearanceColorSampler::Callbacks appearance_color_callbacks();
  std::vector<core::AnimationPropertyAddress> material_addresses(std::string_view field, bool path) const;
  std::vector<core::AnimationPropertyAddress> gradient_field_addresses(bool path) const;
  void guard_gradient_sampling(QWidget& controls);
  QVBoxLayout *fill_slot_{}, *stroke_slot_{};
  FillSettingsControls* fill_settings_{};
  StrokeSettingsControls* stroke_settings_{};
  vecto::ui::ScrubbableDoubleSpinBox *opacity_{}, *blur_radius_{}, *shadow_x_{},
      *shadow_y_{};
  QWidget* radius_row_{};
  ColorCard* shadow_color_{};
  // Inner Shadow: flips between a dark Multiply shadow and a white Screen highlight.
  QPushButton* inner_shadow_switch_{};
  void refresh_inner_shadow_switch(const core::Document& sampled, core::EffectType type);
  void switch_inner_shadow_tone();
  ColorPickerPopover* shadow_picker_{};
  core::Color shadow_default_{};
  bool shadow_mixed_{};
  application::ColorExposureSession shadow_exposure_;
  std::unique_ptr<ColorPickerAnimationBindings> shadow_color_keys_;
  AdvancedEffectControls* advanced_effect_{};
  std::unique_ptr<AppearanceColorEditSession> appearance_color_session_;
  std::vector<core::AppearanceEntrySelection> gesture_entries_;
  std::vector<core::EffectSelection> gesture_effects_;
  std::vector<core::EffectSelection> color_effects_;
  bool shadow_picker_open_{};
  bool refreshing_{};
  QPointer<QWidget> shadow_picker_owner_;
  inline static std::optional<core::AppearanceEntrySelection> copied_entry_;
  inline static std::optional<core::EffectSelection> copied_effect_;
  // Cancels (including a failed submission) report, then notify and refresh;
  // commits pass their own completion.
  void cancelled(const core::ActionResult& result);
  EditGesture shadow_edit_{editor_, [this](QString message) { fail(std::move(message)); },
      [this](const core::ActionResult& result) { cancelled(result); },
      [this] { shadow_exposure_.clear(); color_effects_.clear(); }};
  EditGesture parameter_edit_{editor_, [this](QString message) { fail(std::move(message)); },
      [this](const core::ActionResult& result) { cancelled(result); },
      [this] { gesture_entries_.clear(); gesture_effects_.clear(); }};
};

#include "slice005_gesture_lifecycle.inc"

}  // namespace vecto::ui::windows
