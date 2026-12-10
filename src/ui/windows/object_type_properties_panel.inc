// Shared Object tab for authored parameters and component controls.
class ObjectTypePropertiesPanel final : public QScrollArea {
 public:
  ObjectTypePropertiesPanel(core::EditorServices& editor, std::function<void()> changed,
                           std::function<void()> preview,
                           std::function<void(QString)> failed,
                           std::function<void(core::Uuid)> pick_blend_spine,
                           std::function<void()> add_rig_chain,
                           const std::vector<core::PropertyDescriptor>& schema,
                           QWidget* parent = nullptr);
  std::function<void(std::vector<core::Uuid>, bool)> pick_dimension;
  void refresh(const std::vector<core::PropertyDescriptor>& descriptors,
               QJsonObject* section_timings = nullptr);

 private:
#include "slice015_blend_controls.inc"
#include "slice_grid_controls.inc"
#include "pattern_grid_controls.inc"
#include "qr_code_controls.inc"
#include "perspective_controls.inc"
#include "bone_controls.inc"

  struct NumberField final {
    std::string id;
    vecto::ui::NumericField* control{};
    AnimationKeyButton* key{};
    bool integral{};
  };

  void add_number(QBoxLayout* layout, QString label, std::string_view id,
                  double default_value, double minimum, bool integral = false);
  class SelectionObjectControls* selections_{};
  class CharacterControls* character_{};
  class CharacterActionsControls* actions_{};
  class GameCharacterControls* game_character_{};  // GAME-004
  DimensionControls* dimensions_{};
  class BarcodeControls* barcode_{};
  std::vector<class ParticleSectionControls*> particle_sections_;
  void setup_live_paint_controls(QWidget* parent, QVBoxLayout* layout);
  LivePaintFillControls* live_paint_fills_{};
  class MaterialChannelList* material_channels_{};

  void commit();

  void cancel();

  core::EditorServices& editor_;
#include "recording_cleanup_controls.inc"
  std::function<void()> changed_;
  std::function<void()> preview_;
  std::function<void(QString)> failed_;
  std::function<void(core::Uuid)> pick_blend_spine_;
  std::function<void()> add_rig_chain_;
  std::vector<NumberField> fields_;
  QComboBox* filter_application_{};
  QComboBox* tetromino_shape_{}, *particle_space_{};
  AnimationKeyButton* tetromino_shape_key_{}, *particle_space_key_{};
  QComboBox* fractal_algorithm_{};
  AnimationKeyButton* fractal_algorithm_key_{};
  AnimationKeyButton* filter_application_key_{};
  QComboBox *blend_spacing_{}, *blend_align_{}, *grid_spacing_mode_{}; ObjectReferencePicker* blend_spine_{};
  QComboBox* blend_color_space_{};
  AnimationKeyButton* blend_color_space_key_{};
  QComboBox* blend_draw_order_{};
  AnimationKeyButton* blend_draw_order_key_{};
  QComboBox* blend_shape_spline_{};
  AnimationKeyButton* blend_shape_spline_key_{};
  QComboBox* blend_color_spline_{};
  AnimationKeyButton* blend_color_spline_key_{};
  MixedStateCheckBox* blend_longest_hue_route_{};
  AnimationKeyButton* blend_longest_hue_route_key_{};
  NodeProfileTabs* blend_profiles_{};
  bool supports(std::string_view id) const;
  std::vector<std::string> property_ids_;
  QWidget* blend_spine_row_{};
  std::vector<QWidget*> blend_group_titles_;
  QWidget* blend_interpolation_title_{};
  MixedStateCheckBox *grid_spacing_linked_{}, *grid_vertical_lines_{},
      *grid_horizontal_lines_{};
  MixedStateCheckBox *double_sided_{}, *blend_enabled_{},
      *blend_reverse_spine_{}, *blend_reverse_stacking_{}, *blend_combine_effects_{},
      *blend_range_map_full_{}, *blend_range_wrap_{},
      *blend_reverse_a_{}, *blend_reverse_b_{};
  AnimationKeyButton* double_sided_key_{};
  AnimationKeyButton* blend_enabled_key_{};
  AnimationKeyButton* blend_spacing_key_{};
  AnimationKeyButton* blend_align_key_{};
  AnimationKeyButton* blend_reverse_spine_key_{};
  AnimationKeyButton* blend_reverse_stacking_key_{};
  AnimationKeyButton* blend_combine_effects_key_{};
  AnimationKeyButton* blend_range_map_full_key_{};
  AnimationKeyButton* blend_range_wrap_key_{};
  AnimationKeyButton* blend_reverse_a_key_{};
  AnimationKeyButton* blend_reverse_b_key_{};
  QLabel* status_{};
  bool refreshing_{};
};
