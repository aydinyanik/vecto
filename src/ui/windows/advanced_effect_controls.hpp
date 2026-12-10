#pragma once
#include "idle_prebuilder.hpp"
#include "effector_assignment_controls.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "neighborhood_effect_controls.hpp"
#include "dither_effect_controls.hpp"
#include "transition_effect_controls.hpp"
#include "mask_controls.hpp"
#include "merge_effect_controls.hpp"
#include "mask_labels.hpp"
#include "slice_effect_controls.hpp"
#include "coordinate_space_controls.hpp"
#include "recursive_repeat_controls.hpp"
#include "bevel_effect_controls.hpp"
#include "contour_effect_controls.hpp"
#include "fx_reference_controls.hpp"
#include "object_image_controls.hpp"
#include "rasterize_attribute_controls.hpp"
#include "combine_channels_controls.hpp"
#include "st_map_effect_controls.hpp"
#include "procedural_texture_controls.hpp"
#include "focus_blur_effect_controls.hpp"
#include "surface_map_effect_controls.hpp"
#include "spectral_refraction_controls.hpp"
#include "light_wrap_effect_controls.hpp"
#include "tone_effect_controls.hpp"
#include "speed_lines_effect_controls.hpp"
#include "rain_drops_effect_controls.hpp"
#include "lens_flare_effect_controls.hpp"
#include "corner_pin_effect_controls.hpp"
#include "lens_distortion_controls.hpp"
#include "swirl_effect_controls.hpp"
#include "hsv_curves_controls.hpp"
#include "posterize_effect_controls.hpp"
#include "threshold_effect_controls.hpp"
#include "invert_colors_effect_controls.hpp"
#include "ocio_effect_controls.hpp"
#include "kuwahara_effect_controls.hpp"
#include "fx_group_repeat_controls.hpp"
#include "fx_switch_controls.hpp"
#include "sharpen_effect_controls.hpp"
#include "round_corners_effect_controls.hpp"
#include "distance_effect_controls.hpp"
#include "curvature_effect_controls.hpp"
#include "ambient_occlusion_effect_controls.hpp"
#include "flood_fill_effect_controls.hpp"
#include "stroke_effect_controls.hpp"
#include "video_denoise_effect_controls.hpp"
#include "flow_blur_effect_controls.hpp"
#include "reaction_diffusion_effect_controls.hpp"
#include "lenia_effect_controls.hpp"
#include "compression_cleanup_effect_controls.hpp"
#include "ink_lines_effect_controls.hpp"
#include "deflicker_effect_controls.hpp"
#include "nan_cleanup_effect_controls.hpp"
#include "fx_baker_effect_controls.hpp"
#include "crosshatch_effect_controls.hpp"
#include "display_effect_controls.hpp"
#include "refine_matte_effect_controls.hpp"
#include "seamless_blend_effect_controls.hpp"
#include "sdf_blend_effect_controls.hpp"
#include "vignette_effect_controls.hpp"
#include "color_simplify_effect_controls.hpp"
#include "remove_small_details_effect_controls.hpp"
#include "edge_smoothing_effect_controls.hpp"
#include "mosaic_effect_controls.hpp"
#include "halftone_effect_controls.hpp"
#include "color_adjustment_controls.hpp"
#include "delta_keyer_controls.hpp"
#include "auto_gain_effect_controls.hpp"
#include "noise_texture_effect_controls.hpp"
#include "kaleidoscope_pattern_preview.hpp"
#include "lens_preview_binding.hpp"
#include "object_reference_picker.hpp"
#include "compact_appearance_color_control.hpp"
#include "lazy_effect_controls.hpp"

#include "vecto/core/editor_types.hpp"
#include "vecto/core/effect_animation.hpp"
#include "blend_mode_popup.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "noise_animation_controls.hpp"
#include "canonical_noise_remap_control.hpp"
#include "spline_profile_editor.hpp"
#include "histogram_controls.hpp"
#include "levels_range_editor.hpp"
#include "expanded_curve_window.hpp"
#include "hold_compare_button.hpp"
#include "ui_theme.hpp"
#include "../numeric_field.hpp"

#include <QtCore/QTimer>
#include <QtCore/QSignalBlocker>

#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include <QtGui/QAction>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtCore/QPointer>
#include <QtWidgets/QPushButton>
#include <QtCore/QString>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

// Advanced authored controls for spatial and color FX. Numeric fields use the
// canonical scrub gesture; curve edits use the shared Bézier profile surface.
class AdvancedEffectControls final : public QWidget {
 public:
  using SelectionProvider =
      std::function<std::vector<core::EffectSelection>(core::EffectType)>;

  AdvancedEffectControls(core::EditorServices& editor, SelectionProvider selected,
                         std::function<void()> changed,
                         std::function<void()> previewed,
                         std::function<void(QString)> failed,
                         QWidget* parent = nullptr,
                         const std::function<void(const QString&)>& progress = {});

  QWidget* commonControls() const;
  // Spread with its key; the inspector shows it to the right of Radius.
  QWidget* spreadRow() const;
  QWidget* groupBehaviorControls() const;
  QWidget* fieldsPage() const;
  // The Mask tab of FX Graph nodes (their Mask input's settings), hosted as a peer tab.
  QWidget* maskInputPage() const;

  ~AdvancedEffectControls() override;

  // Builds the effect families still pending construction during idle time,
  // one family per IdlePrebuilder unit. setEffect() builds any that remain
  // before it shows an effect that uses one of them.
  void prebuild();
  void setEffect(const core::EffectEntry* effect);

 private:
  // Family construction deferred past the constructor, in authored layout order.
  StagedBuild stages_;
  // Adds a stage that fills its own slot of `layout` and leaves its families hidden;
  // `now` builds it at once.
  void add_stage(QVBoxLayout& layout, std::function<void(QVBoxLayout*)> build, bool now = false);
  // setEffect() while stages are pending: the compositing rows only.
  void refresh_unstaged();
  void refresh_blend_mode(const std::vector<const core::EffectEntry*>& entries);
  void connect_numeric_field(vecto::ui::ScrubbableDoubleSpinBox* field);
  // Builds of the lazily built families; prebuild() queues them for idle time.
  std::vector<std::function<void()>> lazy_prebuilds_;
  QComboBox* shadow_space_{};
  QWidget* shadow_space_row_{};
  void setup_shadow_space(QVBoxLayout* root);
  void refresh_shadow_space();
  std::vector<core::EffectSelection> shadow_space_targets() const;
#include "advanced_effect_small_helpers.inc"
#include "advanced_fx_group_controls.inc"
#include "advanced_effect_echo_controls.inc"
#include "advanced_effect_motion_blur_controls.inc"
#include "advanced_effect_projected_shadow_controls.inc"
#include "advanced_effect_light_controls.inc"
#include "advanced_effect_animation_controls.inc"
#include "advanced_effect_blur_controls.inc"
#include "advanced_effect_lens_controls.inc"
#include "advanced_effect_fields.inc"
#include "advanced_effect_kaleidoscope_controls.inc"
#include "advanced_effect_temporal_shift_controls.inc"
  QWidget* datamosh_{};
  std::vector<EffectNumber> datamosh_numbers_;
  void setup_datamosh(QVBoxLayout* root);
  void refresh_datamosh();
  QWidget* ink_bleed_{};
  std::vector<EffectNumber> ink_bleed_numbers_;
  void setup_ink_bleed(QVBoxLayout* root);
  void refresh_ink_bleed();
  QWidget* organic_flow_{};
  std::vector<EffectNumber> organic_flow_numbers_;
  QComboBox* organic_channel_{};
  MixedStateCheckBox* organic_invert_{};
  NoiseSettingsControl* organic_noise_{};
  CanonicalNoiseRemapControl* organic_noise_remap_{};
  SplineProfileEditor* organic_source_remap_{};
  void setup_organic_flow(QVBoxLayout* root);
  void setup_organic_source_remap(QVBoxLayout* layout);
  void refresh_organic_flow();
  std::vector<core::AnimationPropertyAddress> organic_point_addresses() const;
#include "advanced_effect_transform_controls.inc"
#include "advanced_effect_channel_shuffle_controls.inc"
  QWidget* unmultiply_{};
  CompactAppearanceColorControl* unmultiply_color_{};
  void setup_unmultiply(QVBoxLayout* root);
  void refresh_unmultiply();
  QWidget* gradient_map_{};
  QWidget* gradient_map_position_{};
  std::vector<EffectNumber> gradient_map_numbers_;
  std::vector<std::function<void()>> gradient_map_enum_refresh_;
  void setup_gradient_map(QVBoxLayout* root);
  void refresh_gradient_map();
#include "advanced_effect_normal_map_controls.inc"
#include "advanced_effect_fragment_shift_controls.inc"
  QWidget* databend_{};
  MixedStateCheckBox* databend_alpha_{};
  std::vector<EffectNumber> databend_numbers_;
  std::vector<std::function<void()>> databend_combo_refresh_;
  std::vector<QWidget*> databend_bit_rows_, databend_slip_rows_;
  void setup_databend(QVBoxLayout* root);
  void refresh_databend();
#include "advanced_effect_pixel_sort_controls.inc"
#include "advanced_effect_morphology_controls.inc"
#include "advanced_effect_chromatic_controls.inc"

#include "advanced_effect_selection_helpers.inc"

  void apply_mixed_state();

  core::EffectProperties field_properties(QDoubleSpinBox* field) const;

  void refresh_levels();

  bool begin_gesture(bool common = false);

  void stream(const core::EffectProperties& properties);

  void apply_once(const core::EffectProperties& properties, std::string label);

  void update_local(const core::EffectProperties&);

  void commit_gesture();
  void cancel_gesture();

#include "advanced_effect_curve_compare.inc"
#include "advanced_effect_curve_view.inc"
#include "advanced_effect_curve_point_controls.inc"
#include "advanced_effect_curve_controls.inc"
#include "advanced_effect_curve_histogram.inc"
#include "advanced_effect_levels_controls.inc"

  core::EditorServices& editor_;
  LazyEffectControls<NeighborhoodEffectControls> neighborhood_;
  LazyEffectControls<DitherEffectControls> dither_;
  LazyEffectControls<TransitionEffectControls> transition_;
  LazyEffectControls<MaskControls> masks_;
  MaskControls* mask_input_{};
  QWidget* mask_input_page_{};
  LazyEffectControls<MergeEffectControls> merge_;
  // FX Graph Repeat End and Switch (docs/features/fx-graph.md, section 17).
  LazyEffectControls<FxGroupRepeatControls> fx_repeat_zone_;
  LazyEffectControls<FxSwitchControls> fx_switch_;
  LazyEffectControls<SliceEffectControls> slice_;
  LazyEffectControls<CoordinateSpaceControls> coordinate_space_;
  LazyEffectControls<RecursiveRepeatControls> recursive_repeat_;
  LazyEffectControls<BevelEffectControls> bevel_;
  LazyEffectControls<ContourEffectControls> contour_;
  LazyEffectControls<FxReferenceControls> fx_reference_;
  LazyEffectControls<ObjectImageControls> object_image_;
  LazyEffectControls<RasterizeAttributeControls> rasterize_attribute_;
  LazyEffectControls<CombineChannelsControls> combine_channels_;
  LazyEffectControls<StMapEffectControls> st_map_;
  LazyEffectControls<ProceduralTextureControls> slope_blur_;
  LazyEffectControls<ProceduralTextureControls> texture_blend_;
  LazyEffectControls<FocusBlurEffectControls> focus_blur_;
  LazyEffectControls<SurfaceMapEffectControls> surface_map_;
  LazyEffectControls<SpectralRefractionControls> spectral_refraction_;
  LazyEffectControls<LightWrapEffectControls> light_wrap_;
  LazyEffectControls<ToneEffectControls> tone_;
  LazyEffectControls<SpeedLinesEffectControls> speed_lines_;
  LazyEffectControls<RainDropsEffectControls> rain_drops_;
  LazyEffectControls<LensFlareEffectControls> lens_flare_;
  LazyEffectControls<CornerPinEffectControls> corner_pin_;
  LazyEffectControls<LensDistortionControls> lens_distortion_;
  LazyEffectControls<SwirlEffectControls> swirl_;
  LazyEffectControls<HsvCurvesControls> hsv_curves_;
  LazyEffectControls<PosterizeEffectControls> posterize_;
  LazyEffectControls<ThresholdEffectControls> threshold_;
  LazyEffectControls<InvertColorsEffectControls> invert_colors_;
  LazyEffectControls<OcioEffectControls> ocio_;
  LazyEffectControls<KuwaharaEffectControls> kuwahara_;
  LazyEffectControls<FxGroupRepeatControls> fx_group_repeat_;
  LazyEffectControls<SharpenEffectControls> sharpen_;
  LazyEffectControls<RoundCornersEffectControls> round_corners_;
  LazyEffectControls<DistanceEffectControls> distance_;
  LazyEffectControls<CurvatureEffectControls> curvature_;
  LazyEffectControls<AmbientOcclusionEffectControls> ambient_occlusion_;
  LazyEffectControls<FloodFillEffectControls> flood_fill_;
  LazyEffectControls<StrokeEffectControls> stroke_;
  LazyEffectControls<VideoDenoiseEffectControls> video_denoise_;
  LazyEffectControls<ReactionDiffusionEffectControls> reaction_diffusion_;
  LazyEffectControls<LeniaEffectControls> lenia_;
  LazyEffectControls<FlowBlurEffectControls> flow_blur_;
  LazyEffectControls<CompressionCleanupEffectControls> compression_cleanup_;
  LazyEffectControls<InkLinesEffectControls> ink_lines_;
  LazyEffectControls<DeflickerEffectControls> deflicker_;
  LazyEffectControls<NanCleanupEffectControls> nan_cleanup_;
  LazyEffectControls<FxBakerEffectControls> fx_baker_;
  LazyEffectControls<CrosshatchEffectControls> crosshatch_;
  LazyEffectControls<DisplayEffectControls> display_;
  LazyEffectControls<RefineMatteEffectControls> refine_matte_;
  LazyEffectControls<SeamlessBlendEffectControls> seamless_blend_;
  LazyEffectControls<SdfBlendEffectControls> sdf_blend_;
  LazyEffectControls<VignetteEffectControls> vignette_;
  LazyEffectControls<ColorSimplifyEffectControls> color_simplify_;
  LazyEffectControls<RemoveSmallDetailsEffectControls> remove_small_details_;
  LazyEffectControls<EdgeSmoothingEffectControls> edge_smoothing_;
  LazyEffectControls<MosaicEffectControls> mosaic_;
  LazyEffectControls<HalftoneEffectControls> halftone_;
  LazyEffectControls<ColorAdjustmentControls> color_replace_,color_overlay_,temperature_tint_,shadows_highlights_;
  LazyEffectControls<DeltaKeyerControls> delta_keyer_;
  LazyEffectControls<AutoGainEffectControls> auto_gain_;
#include "advanced_effect_specialized_controls.inc"
  LazyEffectControls<NoiseTextureEffectControls> noise_texture_;
  AuthoredControlBindings animation_controls_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  std::optional<core::EffectEntry> effect_;
  std::vector<core::EffectSelection> gesture_effects_;
  QWidget *spatial_{}, *directional_{}, *radial_{}, *path_blur_{},
      *film_grain_{}, *noise_deform_{}, *pixelate_{},
      *chromatic_aberration_{}, *color_{},
      *hsl_{}, *bcg_{}, *levels_{}, *curves_{};
  vecto::ui::ScrubbableDoubleSpinBox *spread_{}, *directional_distance_{},
      *directional_angle_{}, *radial_distance_{}, *path_blur_distance_{},
      *path_blur_radius_{}, *path_blur_strength_{}, *grain_amount_{},
      *grain_size_{}, *grain_roughness_{}, *grain_softness_{},
      *grain_color_amount_{}, *grain_shadows_{}, *grain_midtones_{},
      *grain_highlights_{}, *grain_seed_{}, *grain_evolution_{},
      *noise_deform_amount_x_{}, *noise_deform_amount_y_{}, *pixelate_size_{}, *chromatic_distance_{}, *chromatic_angle_{}, *mix_{},
      *hue_{}, *saturation_{}, *luminance_,
      *colorize_hue_{}, *colorize_saturation_{}, *brightness_{},
      *contrast_{}, *gamma_{}, *levels_black_{}, *levels_white_{}, *levels_gamma_{},
      *levels_output_black_{}, *levels_output_white_{};
  QComboBox *radial_mode_{}, *grain_mapping_{};
  ObjectReferencePicker* path_blur_source_{};
  QTabBar *curves_channel_{}, *levels_channel_{};
  QPushButton* grain_randomize_{};
  NoiseSettingsControl* noise_deform_noise_{};
  CanonicalNoiseRemapControl* noise_deform_remap_{};
  BlendModeButton* blend_{};
  MixedStateCheckBox *grain_monochromatic_{}, *colorize_{}, *linear_light_{};
  QVBoxLayout* curves_layout_{};
  SplineProfileEditor* curve_editor_{};
  QWidget* curve_key_row_{};
  QWidget* curve_point_row_{};
  QWidget* curve_reset_row_{};
  HistogramControls* curve_histogram_{};
  QToolButton* curve_view_button_{};
  HoldCompareButton* curve_compare_button_{};
  std::uint64_t curve_compare_token_{};
  bool curve_compare_destroying_{};
  QPushButton* curve_window_link_{};
  QPointer<ExpandedCurveWindow> curve_window_;
  QPointer<vecto::ui::ScrubbableDoubleSpinBox> curve_numeric_field_;
  bool curve_expanded_open_{};
  vecto::ui::ScrubbableDoubleSpinBox *curve_input_{}, *curve_output_{};
  std::optional<core::EffectCurvePointCoordinate> curve_coordinate_edit_;
  std::array<std::vector<core::Uuid>, 5> curve_selections_;
  std::array<bool, 5> curve_channel_visible_{true, true, true, true, true};
  std::array<QAction*, 5> curve_visibility_actions_{};
  std::size_t displayed_curve_channel_{};
  bool refreshing_{};
  EditGesture effect_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        refresh_after_edit();
      }, [this] { gesture_effects_.clear(); curve_numeric_field_.clear(); }};
};

}  // namespace vecto::ui::windows
