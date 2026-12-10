#include "advanced_effect_controls.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {
#include "advanced_effect_datamosh.inc"
#include "advanced_effect_ink_bleed.inc"
#include "advanced_effect_organic_flow.inc"
#include "advanced_effect_unmultiply.inc"

namespace {
// Whether a family built by a pending stage shows for this FX: every staged family
// shows only for one of these types or categories. Any other FX is shown by its
// lazily built controls and the compositing rows, so it needs no pending stage.
bool staged_families_show(core::EffectType type) {
  using T = core::EffectType;
  const auto category = core::effect_category(type);
  if (category == core::EffectCategory::blur || category == core::EffectCategory::light_and_shadow ||
      category == core::EffectCategory::color)
    return true;
  for (const auto staged : {T::kaleidoscope, T::temporal_shift, T::datamosh, T::ink_bleed, T::organic_flow,
                            T::transform, T::merge, T::fx_repeat, T::fx_switch, T::normal_map,
                            T::fragment_shift, T::databend, T::pixel_sort, T::erode_dilate, T::echo,
                            T::film_grain, T::noise_deform, T::pixelate, T::chromatic_aberration,
                            T::drop_shadow, T::inner_shadow, T::projected_shadow, T::directional_blur,
                            T::radial_blur, T::path_blur, T::lens_blur, T::motion_blur})
    if (type == staged) return true;
  return false;
}

// Merge shows its blend mode as Apply Mode on its Merge tab.
bool shows_blend_mode(core::EffectType type) {
  using T = core::EffectType;
  return type != T::unknown && type != T::bevel_emboss && type != T::merge && type != T::fx_repeat &&
      type != T::fx_switch && type != T::combine_channels;
}
}  // namespace

AdvancedEffectControls::AdvancedEffectControls(core::EditorServices& editor, SelectionProvider selected,
                       std::function<void()> changed,
                       std::function<void()> previewed,
                       std::function<void(QString)> failed,
                       QWidget* parent, const std::function<void(const QString&)>& progress)
  : QWidget(parent), editor_(editor), selected_(std::move(selected)),
      changed_(std::move(changed)), previewed_(std::move(previewed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("AdvancedEffectControls"));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->setAlignment(Qt::AlignTop);
  if (progress) progress(QStringLiteral("Loading effect fields and groups..."));
  setup_effect_fields(layout);
  setup_fx_groups(layout);
  // Hosts place commonControls() as soon as this is constructed, so its blend mode is built now.
  blend_ = new BlendModeButton(this);
  blend_->setObjectName(QStringLiteral("EffectBlendMode"));
  blend_->setAccessibleName(QStringLiteral("Effect blend mode"));
  blend_->setAllowPassThrough(false);
  blend_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  static_cast<QHBoxLayout*>(common_controls_->layout())->insertWidget(
      0, keyed(blend_,"blend_mode", QStringLiteral("Blending mode")), 1);
  blend_->hide();
  // Hosts may move spreadRow() beside their Radius field, so Spread is built now too.
  spatial_ = new QWidget(this);
  auto* spatial_layout = new QHBoxLayout(spatial_);
  spatial_layout->setContentsMargins(0, 0, 0, 0);
  spread_ = field("Spread", "EffectSpreadRadiusField", 0.0, 10000.0, 0.0, 1.0);
  spatial_layout->addWidget(keyed(spread_, "spread_radius"));
  layout->addWidget(spatial_);
  spatial_->hide();
  // An FX shown before the staged families exist still edits its compositing rows.
  blend_->setCallbacks(
      [this](core::BlendMode mode) {
        if (refreshing_) return;
        core::EffectProperties properties; properties.blend_mode = mode;
        stream(properties);
      },
      [this] { cancel_gesture(); },
      [this](core::BlendMode mode) {
        core::EffectProperties properties; properties.blend_mode = mode;
        if (effect_edit_) commit_gesture();
        else apply_once(properties, "Set Effect Blend Mode");
      });
  for (auto* common : {effect_opacity_, group_opacity_, spread_}) connect_numeric_field(common);

  // The effect families hold thousands of widgets that stay hidden until an
  // effect is inspected. Each stage fills its own slot, so stages keep their
  // layout order whenever they run: idle prebuilding runs one per unit, and
  // setEffect() runs the rest only for an FX that shows a staged family. The
  // stages marked `true` only install lazily built families (plus the small
  // Pixelate and Chromatic rows and the Mask input page), so they run now: an
  // FX shown by its own controls needs no pending stage.
  add_stage(*layout, [this](QVBoxLayout* root) { setup_kaleidoscope(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_temporal_shift(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_datamosh(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_ink_bleed(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_organic_flow(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_transform(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_channel_shuffle(root); setup_unmultiply(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_gradient_map(root); });
  add_stage(*layout, [this](QVBoxLayout* root) {
    fx_reference_.install(*root,*this,[](core::EffectType t) { return t == core::EffectType::fx_reference; },
        [this](QWidget* parent) { return new FxReferenceControls(editor_,selected_,changed_,previewed_,failed_,parent); });
    object_image_.install(*root, *this, [](core::EffectType t) { return t == core::EffectType::object_image; },
        [this](QWidget* parent) { return new ObjectImageControls(editor_, selected_, changed_, previewed_, failed_, parent); });
    rasterize_attribute_.install(*root, *this,
        [](core::EffectType t) { return t == core::EffectType::rasterize_attribute; },
        [this](QWidget* parent) { return new RasterizeAttributeControls(editor_, selected_, changed_, failed_, parent); });
    combine_channels_.install(*root, *this, [](core::EffectType t) { return t == core::EffectType::combine_channels; },
        [this](QWidget* parent) {
          return new CombineChannelsControls(editor_, selected_, changed_, previewed_, failed_, parent);
        });
  }, true);
  add_stage(*layout, [this](QVBoxLayout* root) {
    slope_blur_.install(*root, *this, [](core::EffectType type) { return type == core::EffectType::slope_blur; },
        [this](QWidget* parent) {
          return new ProceduralTextureControls(core::EffectType::slope_blur, editor_, selected_, changed_, previewed_, failed_, parent);
        });
    texture_blend_.install(*root, *this, [](core::EffectType type) { return type == core::EffectType::texture_blend; },
        [this](QWidget* parent) {
          return new ProceduralTextureControls(core::EffectType::texture_blend, editor_, selected_, changed_, previewed_, failed_, parent);
        });
    st_map_.install(*root,*this,[](core::EffectType t) { return t == core::EffectType::st_map; },
        [this](QWidget* parent) { return new StMapEffectControls(editor_,selected_,changed_,previewed_,failed_,parent); });
    focus_blur_.install(*root,*this,[](core::EffectType t) { return t == core::EffectType::focus_blur; },
        [this](QWidget* parent) { return new FocusBlurEffectControls(editor_,selected_,changed_,previewed_,failed_,parent); });
  }, true);
  add_stage(*layout, [this](QVBoxLayout* root) { setup_normal_map(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_fragment_shift(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_databend(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_pixel_sort(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_morphology(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_specialized_effects(root, {}); }, true);
  add_stage(*layout, [this](QVBoxLayout* root) { setup_shadow_space(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_projected_shadow(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_light_effect(root); });

  add_stage(*layout, [this](QVBoxLayout* root) {
    directional_ = new QWidget(this);
    auto* directional_layout = new QGridLayout(directional_);
    directional_layout->setContentsMargins(0, 0, 0, 0);
    directional_distance_ = field("Distance", "EffectDirectionalDistanceField",
                                  0.0, 10000.0, 24.0, 1.0);
    directional_angle_ = field("Angle", "EffectDirectionalAngleField",
                               -180.0, 180.0, 0.0, 1.0);
    directional_layout->addWidget(keyed(directional_distance_,"directional_distance"), 0, 0);
    directional_layout->addWidget(keyed(directional_angle_,"directional_angle"), 0, 1);
    root->addWidget(directional_);
    setup_radial_blur(root);
  });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_lens_blur(root); });

  add_stage(*layout, [this](QVBoxLayout* root) {
    path_blur_ = new QWidget(this);
    auto* path_layout = new QGridLayout(path_blur_);
    path_layout->setContentsMargins(0, 0, 0, 0);
    path_layout->addWidget(new QLabel(QStringLiteral("Guide object"), path_blur_), 0, 0);
    path_blur_source_ = make_object_reference_picker(editor_, path_blur_, "EffectPathBlurSource", "Path Blur guide",
        [this](std::optional<core::Uuid> source) {
          core::EffectProperties properties; properties.path_blur_source = source;
          apply_once(properties, "Set Path Blur Guide");
        });
    path_blur_source_->setToolTip(QStringLiteral("Step-keyed evaluated curve reference; None bypasses the guide-dependent blur"));
    path_layout->addWidget(keyed(path_blur_source_, "path_blur_source", QStringLiteral("Guide")), 0, 1);
    path_layout->addWidget(new AttributeGroupTitle(QStringLiteral("Blur"), path_blur_), 1, 0, 1, 2);
    path_blur_distance_ = field("Path Offset", "EffectPathBlurDistanceField",
                                0.0, 10000.0, 24.0, 1.0);
    path_blur_distance_->setToolTip(
        QStringLiteral("Shifts the center of the blur along the guide direction"));
    path_blur_radius_ = field("Blur Radius", "EffectPathBlurRadiusField",
                              0.0, 10000.0, 18.0, 1.0);
    path_blur_radius_->setToolTip(
        QStringLiteral("Spreads samples on both sides of the path offset"));
    path_blur_strength_ = field("Strength", "EffectPathBlurStrengthField",
                                0.0, 1.0, 1.0, 0.01);
    path_layout->addWidget(keyed(path_blur_distance_,"path_blur_distance"), 2, 0);
    path_layout->addWidget(keyed(path_blur_radius_,"path_blur_radius"), 2, 1);
    path_layout->addWidget(keyed(path_blur_strength_,"path_blur_strength"), 3, 0, 1, 2);
    root->addWidget(path_blur_);
  });

  add_stage(*layout, [this](QVBoxLayout* root) {
#include "advanced_effect_film_grain_setup.inc"
  });
  add_stage(*layout, [this](QVBoxLayout* root) {
#include "advanced_effect_noise_deform_setup.inc"
  });
  add_stage(*layout, [this](QVBoxLayout* root) {
#include "advanced_effect_stylize_setup.inc"
  }, true);
  add_stage(*layout, [this](QVBoxLayout* root) { setup_echo(root); });
  add_stage(*layout, [this](QVBoxLayout* root) { setup_motion_blur(root); });
  // After every blur body, so Color interpolation ends each blur's settings.
  add_stage(*layout, [this](QVBoxLayout* root) { setup_blur_color(root); });

  add_stage(*layout, [this](QVBoxLayout* root) {
    color_ = new QWidget(this);
    auto* color_layout = new QVBoxLayout(color_);
    color_layout->setContentsMargins(0, 0, 0, 0);
    mix_ = field("Mix", "EffectAdjustmentMixField", 0.0, 100.0, 100.0, 1.0);
    color_layout->addWidget(keyed(mix_,"adjustment_mix"));

    hsl_ = new QWidget(color_);
    auto* hsl_layout = new QGridLayout(hsl_);
    hsl_layout->setContentsMargins(0, 0, 0, 0);
    hue_ = field("Hue", "EffectHueField", -180.0, 180.0, 0.0, 1.0);
    saturation_ = field("Saturation", "EffectSaturationField", -100.0, 100.0, 0.0, 1.0);
    luminance_ = field("Luminance", "EffectLuminanceField", -100.0, 100.0, 0.0, 1.0);
    colorize_ = new MixedStateCheckBox(QStringLiteral("Colorize"), hsl_);
    colorize_->setObjectName(QStringLiteral("EffectColorize"));
    colorize_hue_ = field("Colorize Hue", "EffectColorizeHueField", 0.0, 360.0, 0.0, 1.0);
    colorize_saturation_ = field("Colorize Saturation", "EffectColorizeSaturationField",
                                 0.0, 100.0, 50.0, 1.0);
    hsl_layout->addWidget(keyed(hue_,"hue_shift"), 0, 0); hsl_layout->addWidget(keyed(saturation_,"saturation"), 0, 1);
    hsl_layout->addWidget(keyed(luminance_,"luminance"), 1, 0, 1, 2);
    hsl_layout->addWidget(new AttributeGroupTitle(QStringLiteral("Colorize"), hsl_), 2, 0, 1, 2);
    hsl_layout->addWidget(keyed(colorize_,"colorize"), 3, 0, 1, 2);
    hsl_layout->addWidget(keyed(colorize_hue_,"colorize_hue"), 4, 0);
    hsl_layout->addWidget(keyed(colorize_saturation_,"colorize_saturation"), 4, 1);
    color_layout->addWidget(hsl_);

    bcg_ = new QWidget(color_);
    auto* bcg_layout = new QGridLayout(bcg_);
    bcg_layout->setContentsMargins(0, 0, 0, 0);
    brightness_ = field("Brightness", "EffectBrightnessField", -100.0, 100.0, 0.0, 1.0);
    contrast_ = field("Contrast", "EffectContrastField", -100.0, 100.0, 0.0, 1.0);
    gamma_ = field("Gamma", "EffectGammaField", 0.01, 10.0, 1.0, 0.01, 3);
    linear_light_ = new MixedStateCheckBox(QStringLiteral("Linear light"), bcg_);
    linear_light_->setObjectName(QStringLiteral("EffectLinearLight"));
    bcg_layout->addWidget(keyed(brightness_,"brightness"), 0, 0); bcg_layout->addWidget(keyed(contrast_,"contrast"), 0, 1);
    bcg_layout->addWidget(keyed(gamma_,"gamma"), 1, 0); bcg_layout->addWidget(keyed(linear_light_,"linear_light"), 1, 1);
    color_layout->addWidget(bcg_);
    setup_levels(color_layout);
    curves_ = new QWidget(color_);
    curves_layout_ = new QVBoxLayout(curves_);
    curves_layout_->setContentsMargins(0, 0, 0, 0);
    setup_curve_channels();
    color_layout->addWidget(curves_);
    setup_expanded_curve_view(color_layout);
    root->addWidget(color_);
  });

  stages_.add([this] {
    bind_default(path_blur_source_, &core::EffectProperties::path_blur_source, core::EffectEntry{}.path_blur_source);
    bind_default(grain_mapping_, &core::EffectProperties::film_grain_mapping, core::EffectEntry{}.film_grain_mapping);
    bind_default(grain_monochromatic_, &core::EffectProperties::film_grain_monochromatic, core::EffectEntry{}.film_grain_monochromatic);
    bind_default(grain_seamless_, &core::EffectProperties::film_grain_seamless, core::EffectEntry{}.film_grain_seamless);
    bind_default(colorize_, &core::EffectProperties::colorize, core::EffectEntry{}.colorize);
    bind_default(linear_light_, &core::EffectProperties::linear_light, core::EffectEntry{}.linear_light);
    connect_numeric();
    connect(grain_mapping_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int index) {
      if (refreshing_ || index < 0) return;
      core::EffectProperties properties;
      properties.film_grain_mapping = static_cast<core::FilmGrainMapping>(index);
      apply_once(properties, "Set Film Grain Mapping");
    });
    connect(grain_monochromatic_, &QCheckBox::clicked, this, [this](bool value) {
      if (refreshing_) return;
      grain_color_amount_->setEnabled(!value);
      core::EffectProperties properties; properties.film_grain_monochromatic = value;
      apply_once(properties, "Set Film Grain Color Mode");
    });
    connect(grain_seamless_, &QCheckBox::clicked, this, [this](bool value) {
      if (refreshing_) return;
      core::EffectProperties properties;
      properties.film_grain_seamless = value;
      apply_once(properties, "Set Film Grain Seamless");
      refresh_grain_seamless();
    });
    connect(grain_randomize_, &QPushButton::clicked, this, [this] {
      if (refreshing_) return;
      core::EffectProperties properties;
      properties.film_grain_seed = static_cast<std::int32_t>(
          QRandomGenerator::global()->generate() & 0x7fffffffU);
      apply_once(properties, "Randomize Film Grain Seed");
      if (effect_) grain_seed_->setValue(effect_->film_grain_seed);
    });
    connect(colorize_, &QCheckBox::clicked, this, [this](bool value) {
      if (refreshing_) return;
      update_colorize_visibility(value);
      core::EffectProperties properties; properties.colorize = value;
      apply_once(properties, "Set HSL Colorize");
    });
    connect(linear_light_, &QCheckBox::clicked, this, [this](bool value) {
      if (refreshing_) return;
      core::EffectProperties properties; properties.linear_light = value;
      apply_once(properties, "Set Linear-Light Processing");
    });
    // add_stage() left every staged family hidden; the next full setEffect() shows the
    // inspected FX's family. An FX already shown by its own controls stays as it is.
  });
}

void AdvancedEffectControls::add_stage(QVBoxLayout& layout, std::function<void(QVBoxLayout*)> build, bool now) {
  auto* slot = new QVBoxLayout;
  slot->setContentsMargins(0, 0, 0, 0);
  slot->setSpacing(layout.spacing());
  layout.addLayout(slot);
  auto stage = [slot, build = std::move(build)] {
    build(slot);
    // A family built while the inspector is shown must not appear before
    // setEffect() decides its visibility, so a partly built surface never shows.
    for (int index = 0; index < slot->count(); ++index)
      if (auto* widget = slot->itemAt(index)->widget()) widget->hide();
  };
  if (now) stage();
  else stages_.add(std::move(stage));
}

void AdvancedEffectControls::prebuild() {
  // add_stage() hides what each stage builds, so one stage per unit is safe even
  // while this inspector is shown (StagedBuild::prebuild() would finish them all).
  for (std::size_t stage = 0; stage < stages_.size(); ++stage)
    IdlePrebuilder::shared().enqueue(this, [this] { stages_.next(); });
  for (auto& build : lazy_prebuilds_) IdlePrebuilder::shared().enqueue(this, std::move(build));
  lazy_prebuilds_.clear();
}

QWidget* AdvancedEffectControls::commonControls() const { return common_controls_; }
QWidget* AdvancedEffectControls::spreadRow() const { return spatial_; }

QWidget* AdvancedEffectControls::groupBehaviorControls() const { return group_behavior_controls_; }

QWidget* AdvancedEffectControls::fieldsPage() const { return effect_fields_; }

QWidget* AdvancedEffectControls::maskInputPage() const { return mask_input_page_; }

AdvancedEffectControls::~AdvancedEffectControls() {
  if (glow_core_color_) { glow_core_color_->cancelEditing(); glow_outer_color_->cancelEditing(); }
  if (unmultiply_color_) unmultiply_color_->cancelEditing();
  curve_compare_destroying_ = true;
  if (curve_compare_button_) curve_compare_button_->cancelPreview();
  if (curve_window_ && curve_expanded_open_) curve_window_->close();
}

void AdvancedEffectControls::setEffect(const core::EffectEntry* effect) {
  // Only an FX that shows a staged family builds the pending stages; any other FX
  // is shown by its lazily built controls and the compositing rows built above.
  if (stages_.pending() && effect && staged_families_show(effect->type)) {
    stages_.finish();
  }
  if (delta_keyer_.gestureActive() && editor_.session.transaction_active()) return;
  if ((color_replace_.gestureActive() || color_overlay_.gestureActive() || temperature_tint_.gestureActive() || shadows_highlights_.gestureActive()) && editor_.session.transaction_active()) return;
  if (hsv_curves_.gestureActive() && editor_.session.transaction_active()) return;
  if (recursive_repeat_.gestureActive() && editor_.session.transaction_active()) return;
  if (corner_pin_.gestureActive() && editor_.session.transaction_active()) return;
  if (lens_distortion_.gestureActive() && editor_.session.transaction_active()) return;
  if ((swirl_.gestureActive() || light_wrap_.gestureActive() || tone_.gestureActive() || speed_lines_.gestureActive() || lens_flare_.gestureActive() || rain_drops_.gestureActive() || color_simplify_.gestureActive() || remove_small_details_.gestureActive() || edge_smoothing_.gestureActive() || mosaic_.gestureActive() || halftone_.gestureActive()) && editor_.session.transaction_active()) return;
  if (editor_.session.transaction_active() &&
       (effect_edit_ || masks_.gestureActive() || merge_.gestureActive() || fx_repeat_zone_.gestureActive() || fx_switch_.gestureActive() || (mask_input_ && mask_input_->gestureActive()) || bevel_.gestureActive() || contour_.gestureActive() || fx_reference_.gestureActive() || object_image_.gestureActive() || combine_channels_.gestureActive() || st_map_.gestureActive() || slope_blur_.gestureActive() || texture_blend_.gestureActive() || focus_blur_.gestureActive() || surface_map_.gestureActive() || spectral_refraction_.gestureActive() || posterize_.gestureActive() || threshold_.gestureActive() || invert_colors_.gestureActive() || ocio_.gestureActive() || kuwahara_.gestureActive() || fx_group_repeat_.gestureActive() || sharpen_.gestureActive() || round_corners_.gestureActive() || distance_.gestureActive() || curvature_.gestureActive() || ambient_occlusion_.gestureActive() || flood_fill_.gestureActive() || stroke_.gestureActive() || video_denoise_.gestureActive() || flow_blur_.gestureActive() || reaction_diffusion_.gestureActive() || lenia_.gestureActive() || compression_cleanup_.gestureActive() || ink_lines_.gestureActive() || deflicker_.gestureActive() || nan_cleanup_.gestureActive() || fx_baker_.gestureActive() || crosshatch_.gestureActive() || display_.gestureActive() || refine_matte_.gestureActive() || seamless_blend_.gestureActive() || sdf_blend_.gestureActive() || vignette_.gestureActive() || auto_gain_.gestureActive() || noise_texture_.gestureActive() || neighborhood_.gestureActive() || dither_.gestureActive() || transition_.gestureActive() || slice_.gestureActive() || coordinate_space_.gestureActive() || echo_curve_gesture() || (curve_editor_ && curve_editor_->gestureActive()))) return;
  const auto requested = effect ? std::optional<core::EffectEntry>{*effect} : std::nullopt;
  if (!requested || !effect_ || requested->id != effect_->id) {
    // Null while their stages are pending.
    if (glow_core_color_) { glow_core_color_->cancelEditing(); glow_outer_color_->cancelEditing(); }
    if (unmultiply_color_) unmultiply_color_->cancelEditing();
  }
  const bool same_curve_effect = requested && effect_ && requested->id == effect_->id;
  if (curve_compare_token_ && curve_compare_button_ && (!requested || !effect_ || requested->id != effect_->id ||
      editor_.effects.effect_compare_token() != curve_compare_token_)) curve_compare_button_->cancelPreview();
  if (!editor_.session.transaction_active()) {
    effect_edit_.release(); gesture_effects_.clear(); curve_numeric_field_.clear();
  }
  if (curve_expanded_open_ && (!requested || requested->type != core::EffectType::curves))
    curve_window_->close();
  refreshing_ = true;
  effect_ = requested;
  refresh_effect_fields();
  neighborhood_.setEffect(effect_ ? &*effect_ : nullptr);
  dither_.setEffect(effect_ ? &*effect_ : nullptr);
  transition_.setEffect(effect_ ? &*effect_ : nullptr);
  masks_.setEffect(effect_ ? &*effect_ : nullptr);
  merge_.setEffect(effect_ ? &*effect_ : nullptr);
  fx_repeat_zone_.setEffect(effect_ ? &*effect_ : nullptr);
  fx_switch_.setEffect(effect_ ? &*effect_ : nullptr);
  if (mask_input_) mask_input_->setEffect(effect_ ? &*effect_ : nullptr);
  slice_.setEffect(effect_ ? &*effect_ : nullptr);
  coordinate_space_.setEffect(effect_ ? &*effect_ : nullptr);
  recursive_repeat_.setEffect(effect_ ? &*effect_ : nullptr);
  corner_pin_.setEffect(effect_ ? &*effect_ : nullptr);
  lens_distortion_.setEffect(effect_ ? &*effect_ : nullptr);
  swirl_.setEffect(effect_ ? &*effect_ : nullptr);
  bevel_.setEffect(effect_ ? &*effect_ : nullptr);
  contour_.setEffect(effect_ ? &*effect_ : nullptr);
  fx_reference_.setEffect(effect_ ? &*effect_ : nullptr);
  object_image_.setEffect(effect_ ? &*effect_ : nullptr);
  rasterize_attribute_.setEffect(effect_ ? &*effect_ : nullptr);
  combine_channels_.setEffect(effect_ ? &*effect_ : nullptr);
  slope_blur_.setEffect(effect_ ? &*effect_ : nullptr);
  texture_blend_.setEffect(effect_ ? &*effect_ : nullptr);
  st_map_.setEffect(effect_ ? &*effect_ : nullptr);
  focus_blur_.setEffect(effect_ ? &*effect_ : nullptr);
  surface_map_.setEffect(effect_ ? &*effect_ : nullptr);
  spectral_refraction_.setEffect(effect_ ? &*effect_ : nullptr);
  light_wrap_.setEffect(effect_ ? &*effect_ : nullptr);
  tone_.setEffect(effect_ ? &*effect_ : nullptr);
  speed_lines_.setEffect(effect_ ? &*effect_ : nullptr);
  rain_drops_.setEffect(effect_ ? &*effect_ : nullptr);
  lens_flare_.setEffect(effect_ ? &*effect_ : nullptr);
  hsv_curves_.setEffect(effect_ ? &*effect_ : nullptr);
  posterize_.setEffect(effect_ ? &*effect_ : nullptr);
  threshold_.setEffect(effect_ ? &*effect_ : nullptr);
  invert_colors_.setEffect(effect_ ? &*effect_ : nullptr);
  ocio_.setEffect(effect_ ? &*effect_ : nullptr);
  kuwahara_.setEffect(effect_ ? &*effect_ : nullptr);
  fx_group_repeat_.setEffect(effect_ ? &*effect_ : nullptr);
  sharpen_.setEffect(effect_ ? &*effect_ : nullptr);
  round_corners_.setEffect(effect_ ? &*effect_ : nullptr);
  distance_.setEffect(effect_ ? &*effect_ : nullptr);
  curvature_.setEffect(effect_ ? &*effect_ : nullptr);
  ambient_occlusion_.setEffect(effect_ ? &*effect_ : nullptr);
  flood_fill_.setEffect(effect_ ? &*effect_ : nullptr);
  stroke_.setEffect(effect_ ? &*effect_ : nullptr);
  video_denoise_.setEffect(effect_ ? &*effect_ : nullptr);
  flow_blur_.setEffect(effect_ ? &*effect_ : nullptr);
  reaction_diffusion_.setEffect(effect_ ? &*effect_ : nullptr);
  lenia_.setEffect(effect_ ? &*effect_ : nullptr);
  compression_cleanup_.setEffect(effect_ ? &*effect_ : nullptr);
  ink_lines_.setEffect(effect_ ? &*effect_ : nullptr);
  deflicker_.setEffect(effect_ ? &*effect_ : nullptr);
  nan_cleanup_.setEffect(effect_ ? &*effect_ : nullptr);
  fx_baker_.setEffect(effect_ ? &*effect_ : nullptr);
  crosshatch_.setEffect(effect_ ? &*effect_ : nullptr);
  display_.setEffect(effect_ ? &*effect_ : nullptr);
  refine_matte_.setEffect(effect_ ? &*effect_ : nullptr);
  seamless_blend_.setEffect(effect_ ? &*effect_ : nullptr);
  sdf_blend_.setEffect(effect_ ? &*effect_ : nullptr);
  vignette_.setEffect(effect_ ? &*effect_ : nullptr);
  color_simplify_.setEffect(effect_ ? &*effect_ : nullptr);
  remove_small_details_.setEffect(effect_ ? &*effect_ : nullptr);
  edge_smoothing_.setEffect(effect_ ? &*effect_ : nullptr);
  mosaic_.setEffect(effect_ ? &*effect_ : nullptr);
  halftone_.setEffect(effect_ ? &*effect_ : nullptr);
  color_replace_.setEffect(effect_ ? &*effect_ : nullptr);
  color_overlay_.setEffect(effect_ ? &*effect_ : nullptr);
  temperature_tint_.setEffect(effect_ ? &*effect_ : nullptr);
  shadows_highlights_.setEffect(effect_ ? &*effect_ : nullptr);
  delta_keyer_.setEffect(effect_ ? &*effect_ : nullptr);
  auto_gain_.setEffect(effect_ ? &*effect_ : nullptr);
  noise_texture_.setEffect(effect_ ? &*effect_ : nullptr);
  if (effect_) sync_local(selected_(effect_->type));
  if (stages_.pending()) {
    refresh_unstaged();
    refreshing_ = false;
    return;
  }
  refresh_echo();
  refresh_motion_blur();
  refresh_fx_groups();
  refresh_wrap_edges();
  refresh_projected_shadow();
  refresh_light_effect();
  refresh_shadow_space();
  refresh_blur_color();
  refresh_lens_blur();
  refresh_kaleidoscope();
  refresh_temporal_shift();
  refresh_datamosh();
  refresh_ink_bleed();
  refresh_organic_flow();
  refresh_transform();
  refresh_channel_shuffle();
  refresh_unmultiply();
  refresh_gradient_map();
  refresh_normal_map();
  refresh_fragment_shift();
  refresh_databend();
  refresh_pixel_sort();
  refresh_morphology();
  if (!effect_) {
    blend_->hide(); spatial_->hide(); directional_->hide(); radial_->hide();
    path_blur_->hide(); film_grain_->hide(); noise_deform_->hide();
    pixelate_->hide(); chromatic_aberration_->hide(); color_->hide();
    clear_curve_editor(); refreshing_ = false; return;
  }
  const auto type = effect_->type;
  blend_->setDefaultValue(core::default_effect_blend_mode(type));
  const bool light = core::effect_category(type) == core::EffectCategory::light_and_shadow &&
      !core::light_effect_without_shadow(type);
  const bool adjustment = core::effect_category(type) == core::EffectCategory::color;
  spatial_->setVisible(light && type != core::EffectType::projected_shadow &&
      (!core::is_radiance_effect(type) || type == core::EffectType::exponential_glow));
  directional_->setVisible(type == core::EffectType::directional_blur);
  radial_->setVisible(type == core::EffectType::radial_blur);
  path_blur_->setVisible(type == core::EffectType::path_blur);
  film_grain_->setVisible(type == core::EffectType::film_grain);
  noise_deform_->setVisible(
      type == core::EffectType::noise_deform);
  pixelate_->setVisible(type == core::EffectType::pixelate);
  chromatic_aberration_->setVisible(
      type == core::EffectType::chromatic_aberration);
  blend_->setVisible(shows_blend_mode(type));
  color_->setVisible(adjustment && !core::is_ocio_effect(type) && type != core::EffectType::color_replace && type != core::EffectType::temperature_tint && type != core::EffectType::color_palette && type != core::EffectType::channel_shuffle && type != core::EffectType::unmultiply && type != core::EffectType::gradient_map && type != core::EffectType::posterize && type != core::EffectType::threshold && type != core::EffectType::invert_colors && type != core::EffectType::auto_gain);
  hsl_->setVisible(type == core::EffectType::hue_saturation_luminance);
  bcg_->setVisible(type == core::EffectType::brightness_contrast_gamma);
  levels_->setVisible(type == core::EffectType::levels);
  curves_->setVisible(type == core::EffectType::curves);
  spread_->setValue(effect_->spread_radius);
  refresh_animation_keys();
  directional_distance_->setValue(effect_->directional_distance);
  directional_angle_->setValue(effect_->directional_angle);
  radial_mode_->setCurrentIndex(static_cast<int>(effect_->radial_blur_mode));
  radial_distance_->setValue(effect_->radial_blur_distance);
  radial_center_x_->setValue(effect_->radial_blur_center_x);
  radial_center_y_->setValue(effect_->radial_blur_center_y);
  path_blur_distance_->setValue(effect_->path_blur_distance);
  path_blur_radius_->setValue(effect_->path_blur_radius);
  path_blur_strength_->setValue(effect_->path_blur_strength);
  grain_amount_->setValue(effect_->film_grain_amount * 100.0);
  grain_size_->setValue(effect_->film_grain_size);
  grain_roughness_->setValue(effect_->film_grain_roughness * 100.0);
  grain_softness_->setValue(effect_->film_grain_softness * 100.0);
  grain_monochromatic_->setChecked(effect_->film_grain_monochromatic);
  grain_color_amount_->setValue(effect_->film_grain_color_amount * 100.0);
  grain_shadows_->setValue(effect_->film_grain_shadows * 100.0);
  grain_midtones_->setValue(effect_->film_grain_midtones * 100.0);
  grain_highlights_->setValue(effect_->film_grain_highlights * 100.0);
  grain_seed_->setValue(effect_->film_grain_seed);
  grain_evolution_->setValue(effect_->film_grain_evolution);
  grain_mapping_->setCurrentIndex(static_cast<int>(effect_->film_grain_mapping));
  noise_deform_amount_x_->setValue(effect_->noise_deform_amount.x);
  noise_deform_amount_y_->setValue(effect_->noise_deform_amount.y);
  noise_deform_noise_->setSettings(effect_->noise_deform_noise);
  pixelate_size_->setValue(effect_->pixelate_size);
  chromatic_distance_->setValue(effect_->chromatic_aberration_distance);
  chromatic_angle_->setValue(effect_->chromatic_aberration_angle);
  path_blur_source_->setReference(effect_->path_blur_source);
  blend_->setMode(effect_->blend_mode, false);
  mix_->setValue(effect_->adjustment_mix * 100.0);
  hue_->setValue(effect_->hue_shift);
  saturation_->setValue(effect_->saturation * 100.0);
  luminance_->setValue(effect_->luminance * 100.0);
  colorize_->setChecked(effect_->colorize);
  colorize_hue_->setValue(effect_->colorize_hue);
  colorize_saturation_->setValue(effect_->colorize_saturation * 100.0);
  brightness_->setValue(effect_->brightness * 100.0);
  contrast_->setValue(effect_->contrast * 100.0);
  gamma_->setValue(effect_->gamma);
  linear_light_->setChecked(effect_->linear_light);
  refresh_levels();
  apply_mixed_state();
  refresh_levels_presentation();
  rebuild_curve_editor(same_curve_effect);
  refreshing_ = false;
}

void AdvancedEffectControls::refresh_unstaged() {
  // The staged families are unbuilt: only the compositing rows and group rows refresh.
  refresh_fx_groups();
  refresh_wrap_edges();
  spatial_->hide();
  if (!effect_) {
    blend_->hide();
    return;
  }
  const auto type = effect_->type;
  blend_->setDefaultValue(core::default_effect_blend_mode(type));
  blend_->setVisible(shows_blend_mode(type));
  spread_->setValue(effect_->spread_radius);
  refresh_animation_keys();
  refresh_blend_mode(selected_intents());
  show_mixed(*spread_, [](const auto& value) { return value.spread_radius; });
}

void AdvancedEffectControls::refresh_blend_mode(const std::vector<const core::EffectEntry*>& entries) {
  const bool blend_mixed = !entries.empty() && std::ranges::any_of(
      entries, [&](const auto* value) {
        return value->blend_mode != entries.front()->blend_mode;
      });
  blend_->setMode(entries.empty() ? effect_->blend_mode
                                  : entries.front()->blend_mode,
                  blend_mixed);
}

void AdvancedEffectControls::apply_mixed_state() {
  if (!effect_) return;
  const auto entries = selected_intents();
  refresh_blend_mode(entries);
  const bool path_source_mixed = !entries.empty() && std::ranges::any_of(
      entries, [&](const auto* value) {
        return value->path_blur_source != entries.front()->path_blur_source;
      });
  path_blur_source_->setMixed(path_source_mixed);
  refresh_radial_blur_mixed();
  const bool grain_mapping_mixed = !entries.empty() && std::ranges::any_of(
      entries, [&](const auto* value) {
        return value->film_grain_mapping != entries.front()->film_grain_mapping;
      });
  grain_mapping_->setProperty("vectoMixed", grain_mapping_mixed);
  grain_mapping_->setAccessibleDescription(grain_mapping_mixed
      ? QStringLiteral("Multiple film grain mappings") : QString{});
  const bool noise_deform_noise_mixed = !entries.empty() && std::ranges::any_of(
      entries, [&](const auto* value) { return value->noise_deform_noise !=
          entries.front()->noise_deform_noise; });
  if (effect_->type == core::EffectType::noise_deform && !effect_edit_) {
    std::vector<core::ScalarNoiseSettings> settings;
    settings.reserve(entries.size());
    for (const auto* value : entries) settings.push_back(value->noise_deform_noise);
    noise_deform_noise_->setMixedSettings(settings);
  }
  noise_deform_noise_->setSeamlessAvailable(effect_->type == core::EffectType::noise_deform &&
                                            selection_inside_pattern(core::EffectType::noise_deform));
  noise_deform_remap_->refresh();
  noise_deform_noise_->setProperty("vectoMixed", noise_deform_noise_mixed);
  noise_deform_noise_->setAccessibleDescription(noise_deform_noise_mixed
      ? QStringLiteral("Selected effects have different noise settings") : QString{});
  const auto curve_channel = static_cast<std::size_t>(curves_channel_->currentIndex());
  const bool curves_mixed = !entries.empty() && std::ranges::any_of(
      entries, [&](const auto* value) {
        return !same_curve_shape(value->curves.channels[curve_channel],
                                 entries.front()->curves.channels[curve_channel]);
      });
  curves_channel_->setProperty("vectoMixed", curves_mixed);
  curves_channel_->setAccessibleDescription(curves_mixed
      ? QStringLiteral("Selected Curves effects have different channel curves") : QString{});
  show_mixed(*spread_, [](const auto& value) { return value.spread_radius; });
  show_mixed(*directional_distance_,
             [](const auto& value) { return value.directional_distance; });
  show_mixed(*directional_angle_,
             [](const auto& value) { return value.directional_angle; });
  show_mixed(*path_blur_distance_,
             [](const auto& value) { return value.path_blur_distance; });
  show_mixed(*path_blur_radius_,
             [](const auto& value) { return value.path_blur_radius; });
  show_mixed(*path_blur_strength_,
             [](const auto& value) { return value.path_blur_strength; });
  show_mixed(*grain_amount_, [](const auto& value) {
    return value.film_grain_amount;
  }, 100.0);
  show_mixed(*grain_size_, [](const auto& value) { return value.film_grain_size; });
  show_mixed(*grain_roughness_, [](const auto& value) {
    return value.film_grain_roughness;
  }, 100.0);
  show_mixed(*grain_softness_, [](const auto& value) {
    return value.film_grain_softness;
  }, 100.0);
  show_mixed(*grain_monochromatic_, [](const auto& value) {
    return value.film_grain_monochromatic;
  });
  grain_color_amount_->setEnabled(grain_monochromatic_->checkState() != Qt::Checked);
  show_mixed(*grain_seamless_, [](const auto& value) {
    return value.film_grain_seamless;
  });
  refresh_grain_seamless();
  show_mixed(*grain_color_amount_, [](const auto& value) {
    return value.film_grain_color_amount;
  }, 100.0);
  show_mixed(*grain_shadows_, [](const auto& value) {
    return value.film_grain_shadows;
  }, 100.0);
  show_mixed(*grain_midtones_, [](const auto& value) {
    return value.film_grain_midtones;
  }, 100.0);
  show_mixed(*grain_highlights_, [](const auto& value) {
    return value.film_grain_highlights;
  }, 100.0);
  show_mixed(*grain_seed_, [](const auto& value) { return value.film_grain_seed; });
  show_mixed(*grain_evolution_, [](const auto& value) {
    return value.film_grain_evolution;
  });
  show_mixed(*noise_deform_amount_x_, [](const auto& value) {
    return value.noise_deform_amount.x;
  });
  show_mixed(*noise_deform_amount_y_, [](const auto& value) {
    return value.noise_deform_amount.y;
  });
  show_mixed(*pixelate_size_, [](const auto& value) {
    return value.pixelate_size;
  });
  show_mixed(*chromatic_distance_, [](const auto& value) {
    return value.chromatic_aberration_distance;
  });
  show_mixed(*chromatic_angle_, [](const auto& value) {
    return value.chromatic_aberration_angle;
  });
  refresh_chromatic_controls();
  show_mixed(*mix_,  [](const auto& value) { return value.adjustment_mix; }, 100.0);
  show_mixed(*hue_, [](const auto& value) { return value.hue_shift; });
  show_mixed(*saturation_, [](const auto& value) { return value.saturation; }, 100.0);
  show_mixed(*luminance_, [](const auto& value) { return value.luminance; }, 100.0);
  show_mixed(*colorize_, [](const auto& value) { return value.colorize; });
  update_colorize_visibility(colorize_->isChecked(), colorize_->checkState() == Qt::PartiallyChecked);
  show_mixed(*colorize_hue_, [](const auto& value) { return value.colorize_hue; });
  show_mixed(*colorize_saturation_,
             [](const auto& value) { return value.colorize_saturation; }, 100.0);
  show_mixed(*brightness_, [](const auto& value) { return value.brightness; }, 100.0);
  show_mixed(*contrast_, [](const auto& value) { return value.contrast; }, 100.0);
  show_mixed(*gamma_, [](const auto& value) { return value.gamma; });
  show_mixed(*linear_light_, [](const auto& value) { return value.linear_light; });
  const auto channel = static_cast<std::size_t>(levels_channel_->currentIndex());
  show_mixed(*levels_black_, [channel](const auto& value) {
    return value.levels.channels[channel].input_black;
  }, 100.0);
  show_mixed(*levels_white_, [channel](const auto& value) {
    return value.levels.channels[channel].input_white;
  }, 100.0);
  show_mixed(*levels_gamma_, [channel](const auto& value) {
    return value.levels.channels[channel].gamma;
  });
  show_mixed(*levels_output_black_, [channel](const auto& value) {
    return value.levels.channels[channel].output_black;
  }, 100.0);
  show_mixed(*levels_output_white_, [channel](const auto& value) {
    return value.levels.channels[channel].output_white;
  }, 100.0);
}

core::EffectProperties AdvancedEffectControls::field_properties(QDoubleSpinBox* field) const {
  core::EffectProperties result;
  for (const auto& entry:datamosh_numbers_) if (entry.control==field) {
    entry.write(result,field->value()); return result;
  }
  for (const auto* numbers : {&organic_flow_numbers_, &ink_bleed_numbers_, &databend_numbers_, &pixel_sort_numbers_, &gradient_map_numbers_, &fragment_shift_numbers_, &channel_shuffle_numbers_, &normal_map_numbers_, &kaleidoscope_numbers_, &lens_numbers_})
    for (const auto& entry : *numbers) if (entry.control == field) {
      entry.write(result, field->value()); return result;
    }
  if (field == temporal_offset_) { result.temporal_shift.emplace().offset = field->value(); return result; }
  if (field == temporal_freeze_at_) { result.temporal_shift.emplace().freeze_at = field->value(); return result; }
  if (field == streaks_count_) { result.streaks_count = static_cast<std::int32_t>(std::llround(field->value())); return result; }
  if (field == morphology_distance_) { result.morphology.emplace().distance = field->value(); return result; }
  if (field == morphology_brightness_) { result.morphology.emplace().brightness_response = field->value(); return result; }
  if (field == morphology_angle_) { result.morphology.emplace().angle = field->value(); return result; }
  if (field == morphology_aspect_) { result.morphology.emplace().aspect = field->value(); return result; }
  if (field == morphology_threshold_) { result.morphology.emplace().highlight_threshold = field->value(); return result; }
  if (field == morphology_knee_) { result.morphology.emplace().highlight_knee = field->value(); return result; }
  if (field == morphology_falloff_) { result.morphology.emplace().falloff = field->value(); return result; }
  if (field == morphology_fringe_) { result.morphology.emplace().fringe = field->value(); return result; }
  for (const auto& entry : transform_numbers_) if (entry.control == field) {
    result.transform.emplace().*entry.patch = field->value() / entry.scale; return result;
  }
  for (const auto& entry : projected_numbers_) if (entry.control == field) {
    result.*entry.edit = field->value() / entry.scale; return result;
  }
  for (const auto& entry : light_numbers_) if (entry.control == field) {
    result.*entry.edit = field->value() / entry.scale; return result;
  }
  if (field == effect_opacity_) result.opacity = field->value() / 100.0;
  else if (field == group_opacity_) result.group_opacity = field->value() / 100.0;
  else if (field == motion_blur_shutter_) result.motion_blur_shutter = field->value();
  else if (field == motion_blur_samples_) result.motion_blur_samples = static_cast<std::int32_t>(std::llround(field->value()));
  else if (field == motion_blur_alignment_) result.motion_blur_alignment = field->value() / 100;
  else if (field == echo_interval_) result.echo_interval = field->value();
  else if (field == echo_copies_) result.echo_copies = static_cast<std::int32_t>(std::llround(field->value()));
  else if (field == echo_spacing_) result.echo_spacing = field->value();
  else if (field == echo_max_distance_) result.echo_max_distance = field->value();
  else if (field == spread_) result.spread_radius = field->value();
  else if (field == directional_distance_)
    result.directional_distance = field->value();
  else if (field == directional_angle_)
    result.directional_angle = field->value();
  else if (field == radial_distance_)
    result.radial_blur_distance = field->value();
  else if (field == radial_center_x_) result.radial_blur_center_x = field->value();
  else if (field == radial_center_y_) result.radial_blur_center_y = field->value();
  else if (field == path_blur_distance_)
    result.path_blur_distance = field->value();
  else if (field == path_blur_radius_)
    result.path_blur_radius = field->value();
  else if (field == path_blur_strength_)
    result.path_blur_strength = field->value();
  else if (field == grain_amount_) result.film_grain_amount = field->value() / 100.0;
  else if (field == grain_size_) result.film_grain_size = field->value();
  else if (field == grain_roughness_)
    result.film_grain_roughness = field->value() / 100.0;
  else if (field == grain_softness_)
    result.film_grain_softness = field->value() / 100.0;
  else if (field == grain_color_amount_)
    result.film_grain_color_amount = field->value() / 100.0;
  else if (field == grain_shadows_)
    result.film_grain_shadows = field->value() / 100.0;
  else if (field == grain_midtones_)
    result.film_grain_midtones = field->value() / 100.0;
  else if (field == grain_highlights_)
    result.film_grain_highlights = field->value() / 100.0;
  else if (field == grain_seed_)
    result.film_grain_seed = static_cast<std::int32_t>(std::llround(field->value()));
  else if (field == grain_evolution_) result.film_grain_evolution = field->value();
  else if (field == noise_deform_amount_x_) result.noise_deform_amount_x = field->value();
  else if (field == noise_deform_amount_y_) result.noise_deform_amount_y = field->value();
  else if (field == pixelate_size_) result.pixelate_size = field->value();
  else if (field == chromatic_distance_)
    result.chromatic_aberration_distance = field->value();
  else if (field == chromatic_angle_)
    result.chromatic_aberration_angle = field->value();
  else if (field == mix_) result.adjustment_mix = field->value() / 100.0;
  else if (field == hue_) result.hue_shift = field->value();
  else if (field == saturation_) result.saturation = field->value() / 100.0;
  else if (field == luminance_) result.luminance = field->value() / 100.0;
  else if (field == colorize_hue_) result.colorize_hue = field->value();
  else if (field == colorize_saturation_) result.colorize_saturation = field->value() / 100.0;
  else if (field == brightness_) result.brightness = field->value() / 100.0;
  else if (field == contrast_) result.contrast = field->value() / 100.0;
  else if (field == gamma_) result.gamma = field->value();
  else if (effect_ && effect_->type == core::EffectType::levels) {
    core::EffectLevelsProperties patch;
    patch.channel = static_cast<core::EffectColorChannel>(levels_channel_->currentIndex());
    const auto channel = static_cast<std::size_t>(patch.channel);
    double lowest_white = 1.0, highest_black = 0.0;
    for (const auto* entry : selected_intents()) {
      lowest_white = std::min(lowest_white, entry->levels.channels[channel].input_white);
      highest_black = std::max(highest_black, entry->levels.channels[channel].input_black);
    }
    if (field == levels_black_)
      patch.input_black = std::min(field->value() / 100.0, std::nextafter(lowest_white, 0.0));
    else if (field == levels_white_)
      patch.input_white = std::max(field->value() / 100.0, std::nextafter(highest_black, 1.0));
    else if (field == levels_gamma_) patch.gamma = field->value();
    else if (field == levels_output_black_) patch.output_black = field->value() / 100.0;
    else if (field == levels_output_white_) patch.output_white = field->value() / 100.0;
    result.levels_channel = std::move(patch);
  }
  return result;
}

void AdvancedEffectControls::refresh_levels() {
  if (!effect_ || effect_->type != core::EffectType::levels) return;
  const QSignalBlocker b1(levels_black_), b2(levels_white_), b3(levels_gamma_);
  const QSignalBlocker b4(levels_output_black_), b5(levels_output_white_);
  const auto& value = effect_->levels.channels[
      static_cast<std::size_t>(levels_channel_->currentIndex())];
  levels_black_->setValue(value.input_black * 100.0);
  levels_white_->setValue(value.input_white * 100.0);
  levels_gamma_->setValue(value.gamma);
  levels_output_black_->setValue(value.output_black * 100.0);
  levels_output_white_->setValue(value.output_white * 100.0);
  refresh_animation_keys();
}

bool AdvancedEffectControls::begin_gesture(bool common) {
  if (effect_edit_) return true;
  if (!effect_) return false;
  gesture_effects_ = selected_(common ? core::EffectType::unknown : effect_->type);
  if (gesture_effects_.empty()) return false;
  if (!effect_edit_.begin("Effect Parameter Gesture")) {
    gesture_effects_.clear();
    refresh_after_edit();
    return false;
  }
  return true;
}

void AdvancedEffectControls::stream(const core::EffectProperties& properties) {
  if (!begin_gesture(properties.opacity.has_value()) ||
      !effect_edit_.check(editor_.effects.set_effect_properties(gesture_effects_, properties))) return;
  update_local(properties);
  previewed_();
}

void AdvancedEffectControls::apply_once(const core::EffectProperties& properties, std::string label) {
  if (!effect_) return;
  const auto result = editor_.effects.set_effect_properties(
      properties.shadow_space ? shadow_space_targets() :
      properties.blur_color_space ? blur_color_targets() :
      properties.blur_protect_alpha ? blur_protect_alpha_targets() :
      properties.wrap_edges ? wrap_edges_targets() :
      selected_(properties.opacity ? core::EffectType::unknown : effect_->type), properties, std::move(label));
  if (!result.ok) return failed_(QString::fromStdString(result.message));
  update_local(properties); changed_();
}

void AdvancedEffectControls::update_local(const core::EffectProperties&) {
  if (effect_) sync_local(effect_edit_ ? gesture_effects_ : selected_(effect_->type));
}

void AdvancedEffectControls::commit_gesture() { effect_edit_.commit(); }

void AdvancedEffectControls::cancel_gesture() { effect_edit_.cancel(); }

QWidget* AdvancedEffectControls::keyed(QWidget* control, std::string field, QString label, bool animatable) {
  const bool levels=field.starts_with("levels.");
  auto provider=[this,field,levels] {
    std::vector<core::AnimationPropertyAddress> result;
    if (!effect_) return result;
    const auto property=levels ? core::effect_levels_field(
        static_cast<std::size_t>(levels_channel_->currentIndex()),std::string_view(field).substr(7)) : field;
    for (const auto& target : field == "shadow_space" ? shadow_space_targets() :
        field == "blur_color_space" ? blur_color_targets() :
        field == "blur_protect_alpha" ? blur_protect_alpha_targets() :
        field == "wrap_edges" ? wrap_edges_targets() :
        selected_(field == "opacity" ? core::EffectType::unknown : effect_->type))
      result.push_back({target.definition,core::effect_animation_property(target.effect,property)});
    return result;
  };
  const auto bound=animation_controls_.row(editor_,control,
      {.animatable=animatable,.label=label,.addresses=std::move(provider)},changed_,failed_,this);
  if(bound.key) {
    bound.key->setProperty("effectAnimationControl",control->objectName());
    bound.key->setProperty("effectAnimationField",QString::fromStdString(field));
  }
  return bound.widget;
}

void AdvancedEffectControls::refresh_animation_keys() {
  animation_controls_.refresh();
}

}  // namespace vecto::ui::windows
