#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/spirograph_deformer.hpp"
#include "vecto/core/wave_deformer.hpp"
#include "../numeric_field.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include "noise_remap_editor.hpp"
#include "node_noise_controls.hpp"
#include "node_profile_tabs.hpp"
#include "mixed_value_widgets.hpp"
#include "deformer_property_defaults.hpp"
#include "property_reset.hpp"
#include "object_reference_picker.hpp"
#include "rig_binding_bone_controls.hpp"
#include "rig_binding_method_control.hpp"
#include "idle_prebuilder.hpp"
#include "collapsible_attribute_section.hpp"
#include "coordinate_mode_row.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QResizeEvent>
#include <QtGui/QStandardItemModel>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

class Slice003Controls final : public QWidget {
 public:
  Slice003Controls(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void(QString)> failed, QWidget* parent = nullptr,
                   std::function<void()> preview = {},
                   std::function<std::optional<core::Uuid>(QPoint)> object_at = {},
                   bool staged = false);

  ~Slice003Controls() override;

  // A staged panel builds its controls after the constructor: prebuild() queues
  // one idle unit per stage, and refresh() builds any still pending.
  void prebuild() { stages_.prebuild(this); }
  void refresh();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
#include "slice003_reference_controls.inc"
  void setup_fit_curve(const std::function<std::optional<core::Uuid>(QPoint)>& object_at);
  // Mesh Rig Binding: Mesh and Solver rows (slice003_rig_mesh_controls.cpp).
  void setup_rig_mesh();
  AttributeGroupTitle *rig_mesh_title_{}, *rig_solver_title_{};
  QLabel *rig_mesh_label_{}, *rig_engine_label_{};
  QComboBox *rig_mesh_mode_{}, *rig_engine_{};
  // One column built once after the last stage (slice_extend_controls_layout.cpp).
  // Refresh only changes visibility and group titles; folds never rebuild controls.
  CollapsibleAttributeSection* fold(QString title);
  void build_layout();
  void refresh_layout(core::DeformerKind kind, bool uniform);
  vecto::ui::NumericField* number_for(std::string_view id) const;
  AttributeGroupTitle *main_title_{}, *overlap_title_{}, *range_title_{}, *noise_title_{},
      *remap_title_{}, *profile_title_{};
  CollapsibleAttributeSection *join_section_{}, *mush_section_{}, *advanced_section_{}, *cage_section_{};
  bool fit_mixed_selection_{};
  bool fit_owns_cage_{true};
  ObjectReferencePicker* fit_boundary_{};
  QLabel* fit_boundary_label_{};
  QCheckBox* fit_auto_cage_{};

  void bind_default(QWidget* field, std::string_view id);

  // Range, decimals, unit and step come from the property catalog.
  vecto::ui::NumericField* spin(QString label, std::string_view id, double default_value,
                               QWidget* parent = nullptr);

  void apply(core::PropertyEdit edit);

  void finish();

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QCheckBox* enabled_{};
  QLabel* affects_label_{};
  QComboBox *targets_{}, *axis_{}, *mode_{}, *space_mode_{}, *noise_direction_{}, *curl_distribution_{};
  NodeNoiseControls* noise_controls_{};
  RigBindingMethodControl* rig_method_{};
  RigBindingBoneControls* rig_bones_{};
  EnvelopeCoordinateRow* envelope_mode_{};
  NoiseRemapEditor* noise_remap_{};
  NodeProfileTabs* pinch_tabs_{};
  NodeProfileTabs* spirograph_tabs_{};
  NodeProfileTabs* spline_tabs_{};
  MixedStateCheckBox* spirograph_rotating_{};
  MixedStateCheckBox* grid_snap_fuse_{};
  ObjectReferencePicker* slice_cutters_{};
  QLabel *slice_cutters_label_{}, *slice_overlap_label_{};
  QCheckBox *slice_symmetric_{}, *slice_reverse_{}, *slice_ends_{}, *slice_smooth_{};
  QComboBox* slice_overlap_{};
  QComboBox* spirograph_alignment_{};
  // Wave profile: Waveform and Bias choices, Whole Cycles (Along Curve only).
  QComboBox *wave_waveform_{}, *wave_bias_{};
  QLabel *wave_waveform_label_{}, *wave_bias_label_{};
  MixedStateCheckBox* wave_whole_cycles_{};
  vecto::ui::NumericField *radial_scale_{}, *radial_rotation_{};
  vecto::ui::NumericField *spline_scale_{}, *spline_rotation_{};
  std::vector<AnimationKeyButton*> radial_keys_;
  ObjectReferencePicker *spline_reference_{}, *rail_reference_{};
  QLabel *spline_reference_label_{}, *rail_reference_label_{};
  QCheckBox *spline_orient_{}, *spline_reverse_{}, *curl_start_{}, *curl_end_{},
      *curl_start_flip_{}, *curl_end_flip_{}, *curl_network_{}, *rig_delta_mush_{};
  QCheckBox *spline_stretch_{}, *spline_baseline_{};
  QComboBox *spline_fit_{}, *spline_boundary_{};
  QLabel *spline_fit_label_{}, *spline_boundary_label_{};
  AnimationKeyButton* strength_key_{};
  vecto::ui::NumericField *strength_{}, *width_{}, *height_{}, *start_{}, *end_{},
      *amplitude_{}, *frequency_{}, *phase_{}, *amount_{};
  std::vector<QObject*> fields_;
  std::vector<std::pair<std::string, vecto::ui::NumericField*>> advanced_fields_;
  bool refreshing_{};
  StagedBuild stages_;
};

}  // namespace vecto::ui::windows
