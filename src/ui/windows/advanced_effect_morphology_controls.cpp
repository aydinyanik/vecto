#include "advanced_effect_controls.hpp"
#include "attribute_tooltips.hpp"
#include "control_default_values.hpp"
#include "idle_prebuilder.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/fx_graph.hpp"
#include "fx_graph_controls.hpp"
#include "attribute_help.hpp"
#include "node_fx_controls.hpp"
#include "ui_theme.hpp"
#include <QtWidgets/QScrollArea>
namespace vecto::ui::windows {
void AdvancedEffectControls::setup_morphology(QVBoxLayout* root) {
  morphology_controls_ = new QWidget(this);
  morphology_controls_->setObjectName(QStringLiteral("MorphologyEffectControls"));
  auto* layout = new QVBoxLayout(morphology_controls_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  morphology_neighborhood_ = new QComboBox(morphology_controls_);
  morphology_neighborhood_->setObjectName(QStringLiteral("morphology.neighborhood"));
  morphology_neighborhood_->setAccessibleName(QStringLiteral("Neighborhood"));
  // Item order matches core::MorphologyNeighborhood.
  morphology_neighborhood_->addItems({QStringLiteral("Square"), QStringLiteral("Circle"), QStringLiteral("Octagon"),
      QStringLiteral("Dodecagon"), QStringLiteral("Diamond"), QStringLiteral("Hexagon"), QStringLiteral("Cross"),
      QStringLiteral("Diagonal Cross"), QStringLiteral("Asterisk"), QStringLiteral("Horizontal"),
      QStringLiteral("Vertical")});
  morphology_neighborhood_->setToolTip(QStringLiteral(
      "Shape of the complete erosion/dilation footprint. Cross, Asterisk and line shapes use one-pixel-wide arms; "
      "Hexagon has left/right vertices. Distance scales, Aspect squashes and Angle rotates the footprint in "
      "owner-local space."));
  const auto neighborhood = [this](core::MorphologyNeighborhood value) {
    core::EffectProperties edit; edit.morphology.emplace().neighborhood = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Erode / Dilate Neighborhood"); if (alive) refresh_morphology();
  };
  bind_property_default(morphology_neighborhood_, core::MorphologySettings{}.neighborhood, neighborhood);
  connect(morphology_neighborhood_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, neighborhood](int value) {
    if (!refreshing_ && value >= 0) neighborhood(core::MorphologyNeighborhood(value));
  });
  layout->addWidget(keyed(morphology_neighborhood_, "morphology.neighborhood", QStringLiteral("Neighborhood")));
  morphology_distance_ = field("Distance", "morphology.distance", -10000, 10000,
      core::MorphologySettings{}.distance, 1, 2);
  morphology_distance_->setToolTip(QStringLiteral(
      "Negative erodes; positive dilates; zero preserves the input. Distance is in owner-local units. "
      "Fields vary the selected neighborhood at each output pixel, including across zero."));
  auto* distance_row = keyed(morphology_distance_, "morphology.distance"); layout->addWidget(distance_row);
  morphology_angle_ = field("Angle", "morphology.angle", -3600, 3600, core::MorphologySettings{}.angle, 1, 1);
  morphology_angle_->setToolTip(QStringLiteral(
      "Rotates the neighborhood in owner-local degrees. Circle is unaffected unless Aspect is nonzero. "
      "Fields vary the rotation at each output pixel; Smooth edges keep it continuous."));
  auto* angle_row = keyed(morphology_angle_, "morphology.angle"); layout->addWidget(angle_row);
  pair_property_rows(layout, distance_row, angle_row);
  morphology_aspect_ = field("Aspect (%)", "morphology.aspect", -100, 100, core::MorphologySettings{}.aspect, 1, 1);
  morphology_aspect_->setToolTip(QStringLiteral(
      "Squashes the footprint before Angle: positive values flatten it vertically (wider), negative values "
      "narrow it horizontally (taller). 0% keeps the shape proportional; 100% leaves a one-pixel line. "
      "Fields vary it at each output pixel; Smooth edges keep it continuous."));
  layout->addWidget(keyed(morphology_aspect_, "morphology.aspect"));
  morphology_alpha_ = new MixedStateCheckBox(QStringLiteral("Alpha Only"), morphology_controls_);
  morphology_alpha_->setObjectName(QStringLiteral("morphology.alpha_only"));
  morphology_alpha_->setToolTip(QStringLiteral(
      "Preserve source colors while changing the silhouette. Turn off to erode or dilate each premultiplied RGBA channel."));
  const auto alpha = [this](bool value) {
    core::EffectProperties edit; edit.morphology.emplace().alpha_only = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Erode / Dilate Alpha Only"); if (alive) refresh_morphology();
  };
  bind_property_default(morphology_alpha_, core::MorphologySettings{}.alpha_only, alpha);
  connect(morphology_alpha_, &QCheckBox::clicked, this, [this, alpha](bool value) { if (!refreshing_) alpha(value); });
  layout->addWidget(keyed(morphology_alpha_, "morphology.alpha_only"));
  morphology_brightness_ = field("Brightness response (%)", "morphology.brightness_response", -100, 100,
      core::MorphologySettings{}.brightness_response, 1, 1);
  layout->addWidget(keyed(morphology_brightness_, "morphology.brightness_response"));
  // Light controls shape dilation; their help text is the catalog's.
  const auto light = [this](const char* label, const char* name, double minimum, double maximum, double step,
      int decimals) {
    auto* control = field(label, name, minimum, maximum, 0, step, decimals);
    control->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromLatin1(name)));
    return control;
  };
  morphology_threshold_ = light("Highlight Threshold (%)", "morphology.highlight_threshold", 0, 1000, 1, 1);
  morphology_knee_ = light("Knee (%)", "morphology.highlight_knee", 0, 100, 1, 1);
  morphology_knee_->setDefaultValue(core::MorphologySettings{}.highlight_knee);
  auto* threshold_row = keyed(morphology_threshold_, "morphology.highlight_threshold");
  auto* knee_row = keyed(morphology_knee_, "morphology.highlight_knee");
  layout->addWidget(threshold_row);
  layout->addWidget(knee_row);
  pair_property_rows(layout, threshold_row, knee_row);
  morphology_falloff_ = light("Falloff (%)", "morphology.falloff", 0, 100, 1, 1);
  morphology_fringe_ = light("Fringe (%)", "morphology.fringe", -50, 50, 1, 1);
  auto* falloff_row = keyed(morphology_falloff_, "morphology.falloff");
  auto* fringe_row = keyed(morphology_fringe_, "morphology.fringe");
  layout->addWidget(falloff_row);
  layout->addWidget(fringe_row);
  pair_property_rows(layout, falloff_row, fringe_row);
  // Falloff Profile: brightness from disc center to edge, shaped by the shared curve editor.
  const auto apply_profile = [this](const std::vector<core::SplineProfilePoint>& points, bool whole) {
    const auto targets = selected_(core::EffectType::erode_dilate);
    if (targets.empty() || !effect_) return core::ActionResult{false, "No selected Erode / Dilate filter"};
    core::EffectProperties edit;
    edit.morphology_profile = core::MorphologyProfileProperties{effect_->id, points, whole};
    const auto result = editor_.effects.set_effect_properties(targets, edit,
        whole ? "Reset Erode / Dilate Falloff Profile" : "Edit Erode / Dilate Falloff Profile");
    if (result.ok) sync_local(targets);
    return result;
  };
  morphology_profile_ = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::effect, {}, "Falloff Profile", {},
      0, 1, {}, [this](std::vector<core::Uuid>) { refresh_animation_keys(); }, [this] { refresh_after_edit(); },
      [this] { refresh_animation_keys(); previewed_(); }, failed_, morphology_controls_,
      [apply_profile](const auto& points, bool) { return apply_profile(points, false); });
  morphology_profile_->setObjectName(QStringLiteral("morphology.profile"));
  morphology_profile_->setDefaultValue(linear_profile_default(1, 0));
  morphology_profile_->setRangePresentation(false, 0, QStringLiteral("Center to Edge"), QStringLiteral("Brightness"));
  morphology_profile_->setWholeProfileApplyCallback(
      [apply_profile](const auto& points, bool) { return apply_profile(points, true); });
  animation_controls_.leading(editor_, morphology_profile_, {.animatable = true,
      .label = QStringLiteral("Falloff Profile points"), .addresses = [this] { return morphology_profile_addresses(); },
      .compound = true}, [this] { refresh_after_edit(); }, failed_, morphology_profile_);
  layout->addWidget(morphology_profile_);
  morphology_quality_ = new QComboBox(morphology_controls_);
  morphology_quality_->setObjectName(QStringLiteral("morphology.edge_quality"));
  morphology_quality_->setAccessibleName(QStringLiteral("Edge Quality"));
  morphology_quality_->addItems({QStringLiteral("Crisp"), QStringLiteral("Smooth")});
  morphology_quality_->setToolTip(QStringLiteral(
      "Crisp snaps Distance and Angle to raster pixels. Smooth interpolates adjacent pixel footprints for continuous "
      "subpixel edges and rotation."));
  const auto quality = [this](core::MorphologyEdgeQuality value) {
    core::EffectProperties edit; edit.morphology.emplace().edge_quality = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Erode / Dilate Edge Quality"); if (alive) refresh_morphology();
  };
  bind_property_default(morphology_quality_, core::MorphologySettings{}.edge_quality, quality);
  connect(morphology_quality_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, quality](int value) {
    if (!refreshing_ && value >= 0) quality(core::MorphologyEdgeQuality(value));
  });
  layout->addWidget(keyed(morphology_quality_, "morphology.edge_quality", QStringLiteral("Edge Quality")));
  root->addWidget(morphology_controls_);
}

void AdvancedEffectControls::refresh_morphology() {
  const bool visible = effect_ && effect_->type == core::EffectType::erode_dilate;
  morphology_controls_->setVisible(visible); if (!visible) return;
  show_mixed(*morphology_distance_, [](const auto& e) { return e.morphology.distance; });
  show_mixed(*morphology_brightness_, [](const auto& e) { return e.morphology.brightness_response; });
  show_mixed(*morphology_angle_, [](const auto& e) { return e.morphology.angle; });
  show_mixed(*morphology_aspect_, [](const auto& e) { return e.morphology.aspect; });
  show_mixed(*morphology_threshold_, [](const auto& e) { return e.morphology.highlight_threshold; });
  show_mixed(*morphology_knee_, [](const auto& e) { return e.morphology.highlight_knee; });
  show_mixed(*morphology_falloff_, [](const auto& e) { return e.morphology.falloff; });
  show_mixed(*morphology_fringe_, [](const auto& e) { return e.morphology.fringe; });
  refresh_morphology_profile();
  show_mixed(*morphology_alpha_, [](const auto& e) { return e.morphology.alpha_only; });
  const auto entries = selected_intents();
  const auto quality = entries.empty() ? effect_->morphology.edge_quality : entries.front()->morphology.edge_quality;
  const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->morphology.edge_quality != quality; });
  set_combo_mixed(*morphology_quality_, mixed, int(quality));
  const auto shape = entries.empty() ? effect_->morphology.neighborhood : entries.front()->morphology.neighborhood;
  set_combo_mixed(*morphology_neighborhood_, std::ranges::any_of(entries,
      [&](const auto* e) { return e->morphology.neighborhood != shape; }), int(shape));
  refresh_animation_keys();
}

void AdvancedEffectControls::refresh_morphology_profile() {
  const auto& profile = effect_->morphology.profile;
  morphology_profile_->setProfile(profile);
  const auto entries = selected_intents();
  const bool compatible = !entries.empty() &&
      std::ranges::all_of(entries, [](const auto* e) { return e->morphology.profile.size() >= 2; });
  const bool endpoints_only = std::ranges::any_of(entries,
      [&](const auto* e) { return e->morphology.profile.size() != profile.size(); });
  auto shared_count = profile.size();
  for (const auto* entry : entries) shared_count = std::min(shared_count, entry->morphology.profile.size());
  morphology_profile_->setEnabled(compatible);
  morphology_profile_->setCorrespondingPointCount(shared_count, endpoints_only);
  morphology_profile_->setProperty("vectoMixed", std::ranges::any_of(entries,
      [&](const auto* e) { return !same_curve_shape(e->morphology.profile, profile); }));
  morphology_profile_->setToolTip(endpoints_only ?
      QStringLiteral("Different point counts: endpoints and shared interior ordinals edit/key together; unmatched "
                     "points stay owner-local. Reset cannot remove animated points.") :
      attribute_tooltip(QStringLiteral("effect.item.morphology.profile.point.*")));
}

std::vector<core::AnimationPropertyAddress> AdvancedEffectControls::morphology_profile_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  if (!effect_ || !morphology_profile_ || !morphology_profile_->isEnabled()) return result;
  const auto targets = selected_(core::EffectType::erode_dilate);
  const auto find = [&](const core::EffectSelection& target) {
    const auto address = core::effect_animation_property(target.effect, "morphology.");
    auto field = std::string_view(address);
    return core::effect_animation_target(editor_.session.document(), target.definition, field);
  };
  const auto primary = std::ranges::find(targets, effect_->id, &core::EffectSelection::effect);
  const auto* source = primary == targets.end() ? nullptr : find(*primary);
  if (!source) return result;
  const auto& points = source->morphology.profile;
  for (const auto& id : morphology_profile_->selected_point_ids()) {
    const auto point = std::ranges::find(points, id, &core::SplineProfilePoint::id);
    if (point == points.end()) continue;
    const auto index = static_cast<std::size_t>(point - points.begin());
    for (const auto& target : targets) {
      const auto* other = find(target);
      if (!other) return {};
      const auto& profile = other->morphology.profile;
      const auto corresponding = core::corresponding_profile_index(index, points.size(), profile.size());
      if (!corresponding) return {};
      const auto mapped = *corresponding;
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) \
      if (core::profile_animation_field_used(ID, mapped, profile.size())) \
        result.push_back({target.definition, core::effect_animation_property(target.effect, \
            core::morphology_profile_field(profile[mapped].id, ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}

void AdvancedEffectControls::setup_motion_blur(QVBoxLayout* root) {
  motion_blur_ = new QWidget(this);
  auto* layout = new QVBoxLayout(motion_blur_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setAlignment(Qt::AlignTop);
  motion_blur_mode_ = new QComboBox(motion_blur_);
  motion_blur_mode_->setObjectName("EffectMotionBlurMode");
  motion_blur_mode_->setAccessibleName("Motion");
  motion_blur_mode_->addItems({QStringLiteral("Object motion"), QStringLiteral("Object + deformation")});
  initialize_property(motion_blur_mode_, static_cast<int>(core::EffectEntry{}.motion_blur_mode));
  motion_blur_mode_->setToolTip(QStringLiteral("Object motion blurs movement only: the current picture is moved along the object's and its parents' transforms. Object + deformation also evaluates the object again inside the shutter, so changes of shape and look blur too. It costs more."));
  layout->addWidget(keyed(motion_blur_mode_, "motion_blur_mode", QStringLiteral("Motion")));
  connect(motion_blur_mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    core::EffectProperties p; p.motion_blur_mode = static_cast<core::MotionBlurMode>(index);
    apply_once(p, "Set Motion Blur Motion");
  });
  motion_blur_rendering_ = new QComboBox(motion_blur_);
  motion_blur_rendering_->setObjectName("EffectMotionBlurRendering");
  motion_blur_rendering_->setAccessibleName("Motion blur rendering");
  motion_blur_rendering_->addItems({QStringLiteral("Anchored"), QStringLiteral("Physical shutter")});
  initialize_property(motion_blur_rendering_, static_cast<int>(core::EffectEntry{}.motion_blur_rendering));
  motion_blur_rendering_->setToolTip(QStringLiteral("Anchored stacks progressively shifted, progressively blurred copies. The nearest copy becomes sharp only at -100% or +100%. At 0% it matches Physical shutter."));
  layout->addWidget(keyed(motion_blur_rendering_, "motion_blur_rendering", QStringLiteral("Rendering")));
  connect(motion_blur_rendering_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    core::EffectProperties p; p.motion_blur_rendering = static_cast<core::MotionBlurRendering>(index);
    apply_once(p, "Set Motion Blur Rendering");
  });
  motion_blur_override_ = new MixedStateCheckBox(QStringLiteral("Override artboard shutter"), motion_blur_);
  motion_blur_override_->setObjectName("EffectMotionBlurOverride");
  motion_blur_override_->setAccessibleName("Override artboard shutter");
  initialize_property(motion_blur_override_, false);
  layout->addWidget(keyed(motion_blur_override_, "motion_blur_override"));
  motion_blur_shutter_ = field("Shutter angle (degrees)", "EffectMotionBlurShutter", 0, 360, 180, 1);
  motion_blur_samples_ = field("Samples", "EffectMotionBlurSamples", 1, 128, 16, 1, 0);
  motion_blur_samples_->setToolTip(QStringLiteral("Anchored: number of progressively blurred copies, including the current-position copy. Physical shutter: temporal integration samples."));
  motion_blur_alignment_ = field("Alignment (%)", "EffectMotionBlurAlignment", -100, 100, 0, 1);
  motion_blur_alignment_->setToolTip(QStringLiteral("Left -100% · Center 0% · Right +100%"));
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Shutter"), motion_blur_));
  layout->addWidget(keyed(motion_blur_shutter_, "motion_blur_shutter"));
  layout->addWidget(keyed(motion_blur_samples_, "motion_blur_samples"));
  layout->addWidget(keyed(motion_blur_alignment_, "motion_blur_alignment"));
  root->addWidget(motion_blur_);
  connect(motion_blur_override_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    core::EffectProperties p; p.motion_blur_override = value;
    apply_once(p, "Override Motion Blur Shutter");
    refresh_after_edit();
  });
}

void AdvancedEffectControls::refresh_motion_blur() {
  const bool active = effect_ && effect_->type == core::EffectType::motion_blur;
  motion_blur_->setVisible(active);
  if (!active) return;
  motion_blur_override_->setChecked(effect_->motion_blur_override);
  show_mixed(*motion_blur_override_, [](const auto& e) { return e.motion_blur_override; });
  const auto entries = selected_intents();
  const bool mode_mixed = std::ranges::any_of(entries, [&](const auto* e) {
    return e->motion_blur_mode != effect_->motion_blur_mode;
  });
  motion_blur_mode_->setCurrentIndex(mode_mixed ? -1 : static_cast<int>(effect_->motion_blur_mode));
  motion_blur_mode_->setProperty("vectoMixed", mode_mixed);
  motion_blur_mode_->setAccessibleDescription(mode_mixed ? QStringLiteral("Multiple motion blur motion choices") : QString{});
  const bool rendering_mixed = std::ranges::any_of(entries, [&](const auto* e) {
    return e->motion_blur_rendering != effect_->motion_blur_rendering;
  });
  motion_blur_rendering_->setCurrentIndex(rendering_mixed ? -1 : static_cast<int>(effect_->motion_blur_rendering));
  motion_blur_rendering_->setProperty("vectoMixed", rendering_mixed);
  motion_blur_rendering_->setAccessibleDescription(rendering_mixed ? QStringLiteral("Multiple motion blur rendering modes") : QString{});
  const bool overrides = effect_->motion_blur_override && std::ranges::all_of(entries,
      [](const auto* e) { return e->motion_blur_override; });
  motion_blur_shutter_->setEnabled(overrides);
  motion_blur_shutter_->setValue(effect_->motion_blur_shutter);
  if (!overrides) {
    std::optional<double> first;
    bool mixed{};
    const auto& document = editor_.session.displayed_document();
    for (const auto& target : selected_(core::EffectType::motion_blur)) {
      const auto* values = document.effects.effect_entries(target.definition, target.effect);
      if (!values) continue;
      const auto at = std::ranges::find(*values, target.effect, &core::EffectEntry::id);
      if (at == values->end()) continue;
      for (const auto& owner : document.appearance.style_owners(target.definition)) {
        const auto* board = document.owning_artboard(owner);
        const double value = at->motion_blur_override ? at->motion_blur_shutter
            : board ? board->timeline.shutter_angle : editor_.timeline.active_timeline().shutter_angle;
        if (!first) first = value;
        else mixed = mixed || *first != value;
      }
    }
    set_numeric_mixed(*motion_blur_shutter_, mixed, first.value_or(editor_.timeline.active_timeline().shutter_angle));
  }
  motion_blur_samples_->setValue(effect_->motion_blur_samples);
  motion_blur_alignment_->setValue(effect_->motion_blur_alignment * 100);
  if (overrides) show_mixed(*motion_blur_shutter_, [](const auto& e) { return e.motion_blur_shutter; });
  show_mixed(*motion_blur_samples_, [](const auto& e) { return e.motion_blur_samples; });
  show_mixed(*motion_blur_alignment_, [](const auto& e) { return e.motion_blur_alignment; }, 100);
}

void AdvancedEffectControls::setup_projected_shadow(QVBoxLayout* root) {
  projected_shadow_ = new QWidget(this);
  auto* grid = new QGridLayout(projected_shadow_);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setHorizontalSpacing(5); grid->setVerticalSpacing(5);
  projected_edge_ = new QComboBox(projected_shadow_);
  projected_edge_->setObjectName("EffectProjectedSourceEdge");
  projected_edge_->setAccessibleName("Source edge");
  projected_edge_->addItems({QStringLiteral("Bottom"), QStringLiteral("Top"),
                             QStringLiteral("Left"), QStringLiteral("Right")});
  projected_edge_->setToolTip(QStringLiteral("Input edge facing the contact line. Use Left or Right for a wall; position the anchor independently."));
  initialize_property(projected_edge_, 0);
  bind_default(projected_edge_, &core::EffectProperties::projected_edge, core::ProjectedShadowEdge::bottom);
  projected_edge_row_ = keyed(projected_edge_, "projected_edge", QStringLiteral("Source edge"));
  grid->addWidget(projected_edge_row_, 1, 0, 1, 2);
  connect(projected_edge_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    core::EffectProperties p; p.projected_edge = static_cast<core::ProjectedShadowEdge>(index);
    apply_once(p, "Set Shadow Source Edge");
  });
  const auto number = [&](const char* label, const char* name, const char* address,
      double core::EffectEntry::* intent, std::optional<double> core::EffectProperties::* edit,
      double low, double high, double scale, int row, int column, int span) {
    auto* control = field(label, name, low * scale, high * scale,
                          (core::EffectEntry{}.*intent) * scale, 1);
    auto* wrapper = keyed(control, address);
    projected_numbers_.push_back({control, wrapper, intent, edit, scale});
    grid->addWidget(wrapper, row + 1, column, 1, span);
    return control;
  };
#define NUMBER(M, LABEL, NAME, LOW, HIGH, SCALE, ROW, COLUMN, SPAN) \
  number(LABEL, NAME, #M, &core::EffectEntry::M, &core::EffectProperties::M, LOW, HIGH, SCALE, ROW, COLUMN, SPAN)
  // Shadow shape first, then the Light / Anchor and Finish groups.
  NUMBER(projected_length, "Shadow reach", "EffectProjectedReach", 0, 10000, 1, 1, 0, 2);
  NUMBER(projected_rotation, "Rotation (degrees)", "EffectProjectedRotation", -360000, 360000, 1, 2, 0, 2)
      ->setToolTip(QStringLiteral("Rotate the projection around its anchor, or the light direction around the source center in Silhouette mode."));
  NUMBER(projected_spread_angle, "Spread angle (degrees)", "EffectProjectedSpreadAngle", 0, 90, 1, 3, 0, 2)
      ->setToolTip(QStringLiteral("Full angular size of the light. Zero is sharp; softness increases with distance from contact. This does not expand the silhouette."));
  NUMBER(projected_separation, "Source-surface distance", "EffectProjectedSeparation", 0, 10000, 1, 4, 0, 2);
  grid->addWidget(new AttributeGroupTitle(QStringLiteral("Light / Anchor"), projected_shadow_), 6, 0, 1, 2);
  NUMBER(projected_light_x, "Light X", "EffectProjectedLightX", -100000, 100000, 1, 6, 0, 1);
  NUMBER(projected_light_y, "Light Y", "EffectProjectedLightY", -100000, 100000, 1, 6, 1, 1);
  NUMBER(projected_anchor_x, "Anchor X (%)", "EffectProjectedAnchorX", -10, 10, 100, 7, 0, 1);
  NUMBER(projected_anchor_y, "Anchor Y (%)", "EffectProjectedAnchorY", -10, 10, 100, 7, 1, 1);
  grid->addWidget(new AttributeGroupTitle(QStringLiteral("Finish"), projected_shadow_), 9, 0, 1, 2);
  NUMBER(projected_fade, "Distance fade (%)", "EffectProjectedFade", 0, 1, 100, 9, 0, 2)
      ->setToolTip(QStringLiteral("Fade opacity along the shadow's reach. 0% keeps full opacity; 100% fades from full opacity at contact to transparent at the far end."));
#undef NUMBER
  const auto toggle = [&](const char* label, const char* name, const char* address,
      bool core::EffectEntry::* intent, std::optional<bool> core::EffectProperties::* edit,
      QGridLayout* into, int row, int column, int span) {
    auto* control = new MixedStateCheckBox(QString::fromUtf8(label), projected_shadow_);
    control->setObjectName(QString::fromLatin1(name));
    control->setAccessibleName(QString::fromUtf8(label));
    initialize_property(control, false); bind_default(control, edit, false);
    projected_toggles_.push_back({control, intent});
    into->addWidget(keyed(control, address), row, column, 1, span);
    connect(control, &QCheckBox::clicked, this, [this, edit](bool value) {
      if (refreshing_) return;
      core::EffectProperties p; (p.*edit) = value;
      apply_once(p, "Set Projected Shadow"); refresh_after_edit();
    });
    return control;
  };
#define TOGGLE(M, LABEL, NAME, INTO, ROW, COLUMN, SPAN) \
  toggle(LABEL, NAME, #M, &core::EffectEntry::M, &core::EffectProperties::M, INTO, ROW, COLUMN, SPAN)
  TOGGLE(projected_silhouette, "Silhouette", "EffectProjectedSilhouette", grid, 0, 0, 2)
      ->setToolTip(QStringLiteral("Cast from every input pixel instead of a contact edge. Light position controls direction; reach, softness and fade start at the silhouette."));
  TOGGLE(projected_perspective, "Perspective", "EffectProjectedPerspective", grid, 11, 0, 2)
      ->setToolTip(QStringLiteral("Optional light perspective. The light handle controls both sideways skew and widening: nearer lights fan out more; distant lights approach parallel projection."));
  QGridLayout* flips{};
  auto* advanced = new CollapsibleAttributeSection(QStringLiteral("Advanced"), [&](QWidget* parent) {
    auto* body = new QWidget(parent);
    flips = new QGridLayout(body);
    flips->setContentsMargins(0, 0, 0, 0); flips->setHorizontalSpacing(5); flips->setVerticalSpacing(5);
    return body;
  }, projected_shadow_);
  advanced->setDefaultExpanded(false);
  TOGGLE(projected_flip_x, "Flip X", "EffectProjectedFlipX", flips, 0, 0, 1);
  TOGGLE(projected_flip_y, "Flip Y", "EffectProjectedFlipY", flips, 0, 1, 1);
  grid->addWidget(advanced, 12, 0, 1, 2);
#undef TOGGLE
  root->addWidget(projected_shadow_);
}

void AdvancedEffectControls::refresh_projected_shadow() {
  const bool active = effect_ && effect_->type == core::EffectType::projected_shadow;
  projected_shadow_->setVisible(active);
  if (!active) return;
  const auto entries = selected_intents();
  const bool anchored = !effect_->projected_silhouette || std::ranges::any_of(entries,
      [](const auto* e) { return !e->projected_silhouette; });
  projected_edge_row_->setVisible(anchored);
  const bool edge_mixed = std::ranges::any_of(entries, [&](const auto* e) {
    return e->projected_edge != effect_->projected_edge;
  });
  projected_edge_->setPlaceholderText(QString(QChar(0x2014)));
  projected_edge_->setCurrentIndex(edge_mixed ? -1 : static_cast<int>(effect_->projected_edge));
  projected_edge_->setProperty("vectoMixed", edge_mixed);
  projected_edge_->setAccessibleDescription(edge_mixed ? QStringLiteral("Multiple source edges") : QString{});
  for (const auto& entry : projected_toggles_) {
    entry.control->setChecked((*effect_).*entry.intent);
    show_mixed(*entry.control, [&](const auto& e) { return e.*entry.intent; });
  }
  for (const auto& entry : projected_numbers_) {
    const bool anchor = entry.intent == &core::EffectEntry::projected_anchor_x ||
        entry.intent == &core::EffectEntry::projected_anchor_y;
    entry.row->setVisible(!anchor || anchored);
    entry.control->setValue(((*effect_).*entry.intent) * entry.scale);
    show_mixed(*entry.control, [&](const auto& e) { return e.*entry.intent; }, entry.scale);
  }
}

#include "advanced_effect_light_setup.inc"
#include "advanced_effect_glow_colors.inc"
#include "advanced_effect_rays_refresh.inc"

void AdvancedEffectControls::connect_numeric() {
  // The constructor connects Opacity, Group Opacity and Spread.
  std::vector fields{motion_blur_shutter_, motion_blur_samples_, motion_blur_alignment_, echo_interval_, echo_copies_, echo_spacing_, echo_max_distance_, directional_distance_, directional_angle_,
    radial_distance_, radial_center_x_, radial_center_y_, path_blur_distance_, path_blur_radius_,
    path_blur_strength_, grain_amount_, grain_size_, grain_roughness_,
    grain_softness_, grain_color_amount_, grain_shadows_, grain_midtones_,
    grain_highlights_, grain_seed_, grain_evolution_, noise_deform_amount_x_,
    noise_deform_amount_y_, pixelate_size_, morphology_distance_, morphology_angle_, morphology_aspect_, morphology_brightness_,
    morphology_threshold_, morphology_knee_, morphology_falloff_, morphology_fringe_, chromatic_distance_, chromatic_angle_, mix_, hue_, saturation_, luminance_,
    colorize_hue_, colorize_saturation_, brightness_, contrast_, gamma_,
    levels_black_, levels_white_, levels_gamma_, levels_output_black_,
    levels_output_white_, temporal_offset_, temporal_freeze_at_};
  for (const auto& entry : projected_numbers_) fields.push_back(entry.control);
  for (const auto& entry : light_numbers_) fields.push_back(entry.control);
  fields.push_back(streaks_count_);
  for (const auto& entry : kaleidoscope_numbers_) fields.push_back(entry.control);
  for (const auto& entry : datamosh_numbers_) fields.push_back(entry.control);
  for (const auto& entry : ink_bleed_numbers_) fields.push_back(entry.control);
  for (const auto& entry : organic_flow_numbers_) fields.push_back(entry.control);
  for (const auto& entry : lens_numbers_) fields.push_back(entry.control);
  for (const auto& entry : transform_numbers_) fields.push_back(entry.control);
  for (const auto& entry : channel_shuffle_numbers_) fields.push_back(entry.control);
  for (const auto& entry : gradient_map_numbers_) fields.push_back(entry.control);
  for (const auto& entry : normal_map_numbers_) fields.push_back(entry.control);
  for (const auto& entry : fragment_shift_numbers_) fields.push_back(entry.control);
  for (const auto& entry : databend_numbers_) fields.push_back(entry.control);
  for (const auto& entry : pixel_sort_numbers_) fields.push_back(entry.control);
  for (auto* value : fields) connect_numeric_field(value);
}

void AdvancedEffectControls::connect_numeric_field(vecto::ui::ScrubbableDoubleSpinBox* value) {
  connect(value, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
          [this, value] {
    if (refreshing_) return;
    set_numeric_mixed(*value, false, value->value());
    stream(field_properties(value));
  });
  value->setEditingCanceledCallback([this] { cancel_gesture(); });
  connect(value, &QDoubleSpinBox::editingFinished, this, [this] { commit_gesture(); });
}

std::vector<const core::EffectEntry*> AdvancedEffectControls::selected_intents() const {
  std::vector<const core::EffectEntry*> result;
  if (!effect_) return result;
  for (const auto& selection : effect_edit_ ? gesture_effects_ : selected_(effect_->type)) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    const auto found = entries ? std::ranges::find(
        *entries, selection.effect, &core::EffectEntry::id)
        : std::vector<core::EffectEntry>::const_iterator{};
    if (entries && found != entries->end() && found->type == effect_->type)
      result.push_back(&*found);
  }
  return result;
}

vecto::ui::ScrubbableDoubleSpinBox* AdvancedEffectControls::field(const char* label, const char* name,
    double minimum, double maximum, double default_value, double step, int decimals) {
  auto* result = new vecto::ui::ScrubbableDoubleSpinBox(this);
  result->setRange(minimum, maximum); result->setDecimals(decimals);
  result->setSingleStep(step); result->setScrubStep(step);
  result->setScrubModifierSteps(step / 10, step * 10);
  result->setDefaultValue(default_value); result->setFieldLabel(QString::fromLatin1(label));
  result->setObjectName(QString::fromLatin1(name));
  result->setAccessibleName(QString::fromLatin1(label));
  return result;
}

QComboBox* AdvancedEffectControls::channel_combo(const char* name, QWidget* parent) {
  auto* result = new QComboBox(parent);
  result->setObjectName(QString::fromLatin1(name));
  result->setAccessibleName(QStringLiteral("Color channel"));
  result->addItems({QStringLiteral("Master"), QStringLiteral("Red"),
                    QStringLiteral("Green"), QStringLiteral("Blue")});
  return result;
}

void AdvancedEffectControls::update_colorize_visibility(bool colorize, bool mixed) {
  hue_->setVisible(mixed || !colorize);
  saturation_->setVisible(mixed || !colorize);
  colorize_hue_->setVisible(mixed || colorize);
  colorize_saturation_->setVisible(mixed || colorize);
}

void AdvancedEffectControls::setup_specialized_effects(
    QVBoxLayout* root, const std::function<void(const QString&)>& progress) {
  if (progress) progress(QStringLiteral("Loading masks and dither filters..."));
  masks_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::mask;},
      [this](QWidget* parent){return new MaskControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  // FX Graph nodes' Mask input: the Mask FX controls on a peer Attributes tab.
  auto* mask_page = new QScrollArea(this);
  mask_page->setObjectName(QStringLiteral("EffectMaskInputPage"));
  mask_page->setFrameShape(QFrame::NoFrame);
  mask_page->setWidgetResizable(true);
  mask_page->setStyleSheet(standard_scrollbar_theme());
  auto* mask_content = new QWidget(mask_page);
  auto* mask_layout = new QVBoxLayout(mask_content);
  mask_layout->setContentsMargins(6, 6, 6, 6);
  mask_input_ = new MaskControls(editor_, selected_, changed_, previewed_, failed_, mask_content, true);
  mask_layout->addWidget(mask_input_);
  mask_layout->addStretch(1);
  mask_page->setWidget(mask_content);
  mask_page->hide();
  mask_input_page_ = mask_page;
  neighborhood_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::neighborhood_filter;},
      [this](QWidget* parent){return new NeighborhoodEffectControls(editor_,
          [this] {return selected_(core::EffectType::neighborhood_filter);},changed_,previewed_,failed_,parent);});
  dither_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::dither || t==core::EffectType::color_palette;},
      [this](QWidget* parent){return new DitherEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading transition and slice effects..."));
  transition_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::transition;},
      [this](QWidget* parent){return new TransitionEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  slice_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::slice;},
      [this](QWidget* parent){return new SliceEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  coordinate_space_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::coordinate_space;},
      [this](QWidget* parent){return new CoordinateSpaceControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading repeat and distortion effects..."));
  recursive_repeat_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::recursive_repeat;},
      [this](QWidget* parent){return new RecursiveRepeatControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  corner_pin_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::corner_pin;},
      [this](QWidget* parent){return new CornerPinEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  lens_distortion_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::lens_distortion;},
      [this](QWidget* parent){return new LensDistortionControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading swirl and noise textures..."));
  swirl_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::swirl;},
      [this](QWidget* parent){return new SwirlEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  // Lenia's controls sit above the shared color ramp, its Color Map.
  lenia_.install(*root, *this, [](core::EffectType type) { return type == core::EffectType::lenia; },
      [this](QWidget* parent) { return new LeniaEffectControls(editor_, selected_, changed_, previewed_, failed_, parent); });
  // Stroke's settings sit above the shared color ramp, its Gradient fill.
  stroke_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::stroke;},
      [this](QWidget* parent){return new StrokeEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  noise_texture_.install(*root,*this,[](core::EffectType t){return core::uses_effect_color_ramp(t);},
      [this](QWidget* parent){return new NoiseTextureEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading bevel and surface effects..."));
  bevel_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::bevel_emboss;},
      [this](QWidget* parent){return new BevelEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  contour_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::contour_lines;},
      [this](QWidget* parent){return new ContourEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  surface_map_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::surface_map;},
      [this](QWidget* parent){return new SurfaceMapEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  spectral_refraction_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::spectral_refraction;},
      [this](QWidget* parent){return new SpectralRefractionControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading light wrap and tone effects..."));
  light_wrap_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::light_wrap;},
      [this](QWidget* parent){return new LightWrapEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  tone_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::tone;},
      [this](QWidget* parent){return new ToneEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  speed_lines_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::speed_lines;},
      [this](QWidget* parent){return new SpeedLinesEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  rain_drops_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::rain_drops;},
      [this](QWidget* parent){return new RainDropsEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  lens_flare_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::lens_flare;},
      [this](QWidget* parent){return new LensFlareEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading HSV and painterly filters..."));
  hsv_curves_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::hsv_curves;},
      [this](QWidget* parent){return new HsvCurvesControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  threshold_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::threshold;},
      [this](QWidget* parent){return new ThresholdEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  posterize_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::posterize;},
      [this](QWidget* parent){return new PosterizeEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  ocio_.install(*root,*this,[](core::EffectType t){return core::is_ocio_effect(t);},
      [this](QWidget* parent){return new OcioEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  invert_colors_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::invert_colors;},
      [this](QWidget* parent){return new InvertColorsEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  kuwahara_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::kuwahara;},
      [this](QWidget* parent){return new KuwaharaEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading sharpening and matte filters..."));
  reaction_diffusion_.install(*root, *this, [](core::EffectType type) { return type == core::EffectType::reaction_diffusion; },
      [this](QWidget* parent) { return new ReactionDiffusionEffectControls(editor_, selected_, changed_, previewed_, failed_, parent); });
  flow_blur_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::flow_blur;},
      [this](QWidget* parent){return new FlowBlurEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  compression_cleanup_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::compression_cleanup;},
      [this](QWidget* parent){return new CompressionCleanupEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  ink_lines_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::ink_lines;},[this](QWidget* parent){return new InkLinesEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  display_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::display;},
      [this](QWidget* parent){return new DisplayEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  crosshatch_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::crosshatch;},
      [this](QWidget* parent){return new CrosshatchEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  setup_temporal_cleanup(root);
  round_corners_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::round_corners;},
      [this](QWidget* parent){return new RoundCornersEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  distance_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::distance;},
      [this](QWidget* parent){return new DistanceEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  curvature_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::curvature;},
      [this](QWidget* parent){return new CurvatureEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  ambient_occlusion_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::ambient_occlusion;},
      [this](QWidget* parent){
        return new AmbientOcclusionEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  flood_fill_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::flood_fill;},
      [this](QWidget* parent){return new FloodFillEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  sharpen_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::sharpen;},
      [this](QWidget* parent){return new SharpenEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  refine_matte_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::refine_matte;},
      [this](QWidget* parent){return new RefineMatteEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  seamless_blend_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::seamless_blend;},
      [this](QWidget* parent){return new SeamlessBlendEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading blending and edge filters..."));
  vignette_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::vignette;},
      [this](QWidget* parent){return new VignetteEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  sdf_blend_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::sdf_blend;},
      [this](QWidget* parent){return new SdfBlendEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  color_simplify_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::color_simplify;},
      [this](QWidget* parent){return new ColorSimplifyEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  remove_small_details_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::remove_small_details;},
      [this](QWidget* parent){return new RemoveSmallDetailsEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  edge_smoothing_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::edge_smoothing;},
      [this](QWidget* parent){return new EdgeSmoothingEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  if (progress) progress(QStringLiteral("Loading color correction and keying..."));
  color_replace_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::color_replace;},
      [this](QWidget* parent){return new ColorAdjustmentControls(core::EffectType::color_replace,editor_,selected_,changed_,previewed_,failed_,parent);});
  color_overlay_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::color_overlay;},
      [this](QWidget* parent){return new ColorAdjustmentControls(core::EffectType::color_overlay,editor_,selected_,changed_,previewed_,failed_,parent);});
  shadows_highlights_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::shadows_highlights;},
      [this](QWidget* parent){return new ColorAdjustmentControls(core::EffectType::shadows_highlights,editor_,selected_,changed_,previewed_,failed_,parent);});
  temperature_tint_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::temperature_tint;},
      [this](QWidget* parent){return new ColorAdjustmentControls(core::EffectType::temperature_tint,editor_,selected_,changed_,previewed_,failed_,parent);});
  delta_keyer_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::delta_keyer;},
      [this](QWidget* parent){return new DeltaKeyerControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  auto_gain_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::auto_gain;},
      [this](QWidget* parent){return new AutoGainEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  // Effect controls build when first shown; prebuild() lets idle time build the rest.
  for (const auto& build : std::initializer_list<std::function<void()>>{
      [this]{masks_.build();},
      [this]{neighborhood_.build();},
      [this]{dither_.build();},
      [this]{transition_.build();},
      [this]{slice_.build();},
      [this]{coordinate_space_.build();},
      [this]{recursive_repeat_.build();},
      [this]{corner_pin_.build();},
      [this]{lens_distortion_.build();},
      [this]{swirl_.build();},
      [this]{noise_texture_.build();},
      [this]{bevel_.build();},
      [this]{contour_.build();},
      [this]{surface_map_.build();},
      [this]{spectral_refraction_.build();},
      [this]{light_wrap_.build();},
      [this]{tone_.build();},
      [this]{speed_lines_.build();},
      [this]{rain_drops_.build();},
      [this]{lens_flare_.build();},
      [this]{hsv_curves_.build();},
      [this]{posterize_.build();},
      [this]{kuwahara_.build();},
      [this]{fx_group_repeat_.build();},
      [this]{sharpen_.build();},
      [this]{round_corners_.build();},
      [this]{distance_.build();},
      [this]{curvature_.build();},
      [this]{ambient_occlusion_.build();},
      [this]{flood_fill_.build();},
      [this]{stroke_.build();},
      [this]{video_denoise_.build();},
      [this]{flow_blur_.build();}, [this]{compression_cleanup_.build();}, [this]{ink_lines_.build();}, [this]{deflicker_.build();}, [this]{nan_cleanup_.build();}, [this]{fx_baker_.build();},
      [this]{crosshatch_.build();},
      [this]{refine_matte_.build();},
      [this]{seamless_blend_.build();},
      [this]{sdf_blend_.build();},
      [this]{vignette_.build();},
      [this]{color_simplify_.build();},
      [this]{remove_small_details_.build();},
      [this]{edge_smoothing_.build();},
      [this]{color_replace_.build();},
      [this]{color_overlay_.build();},
      [this]{temperature_tint_.build();},
      [this]{shadows_highlights_.build();},
      [this]{delta_keyer_.build();},
      [this]{auto_gain_.build();}})
    lazy_prebuilds_.push_back(build);
}

void AdvancedEffectControls::setup_temporal_shift(QVBoxLayout* root) {
  temporal_shift_ = new QWidget(this);
  temporal_shift_->setObjectName(QStringLiteral("TemporalShiftEffectControls"));
  auto* layout = new QVBoxLayout(temporal_shift_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  temporal_offset_ = field("Time Offset", "temporal_shift.offset", -3600, 3600, 0, 1, 4);
  temporal_offset_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.temporal_shift.offset")));
  layout->addWidget(keyed(temporal_offset_, "temporal_shift.offset"));
  temporal_units_ = new QComboBox(temporal_shift_);
  temporal_units_->setObjectName(QStringLiteral("temporal_shift.units"));
  temporal_units_->setAccessibleName(QStringLiteral("Offset units"));
  temporal_units_->addItems({QStringLiteral("Frames"), QStringLiteral("Seconds")});
  temporal_units_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.temporal_shift.units")));
  auto submit_units = [this](core::TemporalShiftUnits value) {
    core::EffectProperties edit; edit.temporal_shift.emplace().units = value;
    apply_once(edit, "Set Temporal Shift Units");
  };
  bind_property_default(temporal_units_, core::TemporalShiftUnits::frames, submit_units);
  connect(temporal_units_, qOverload<int>(&QComboBox::currentIndexChanged), this,
      [this, submit_units](int index) { if (!refreshing_ && index >= 0) submit_units(core::TemporalShiftUnits(index)); });
  layout->addWidget(keyed(temporal_units_, "temporal_shift.units", QStringLiteral("Offset units")));
  temporal_crossfade_ = new MixedStateCheckBox(QStringLiteral("Crossfade"), temporal_shift_);
  temporal_crossfade_->setObjectName(QStringLiteral("temporal_shift.crossfade"));
  temporal_crossfade_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.temporal_shift.crossfade")));
  const auto crossfade = [this](bool value) {
    core::EffectProperties edit; edit.temporal_shift.emplace().crossfade = value;
    apply_once(edit, "Set Temporal Shift Crossfade");
  };
  bind_property_default(temporal_crossfade_, false, crossfade);
  connect(temporal_crossfade_, &QCheckBox::clicked, this, [this, crossfade](bool value) { if (!refreshing_) crossfade(value); });
  layout->addWidget(keyed(temporal_crossfade_, "temporal_shift.crossfade"));
  temporal_freeze_ = new MixedStateCheckBox(QStringLiteral("Freeze Frame"), temporal_shift_);
  temporal_freeze_->setObjectName(QStringLiteral("temporal_shift.freeze"));
  temporal_freeze_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.temporal_shift.freeze")));
  const auto freeze = [this](bool value) {
    core::EffectProperties edit; edit.temporal_shift.emplace().freeze = value;
    apply_once(edit, "Set Temporal Shift Freeze Frame");
  };
  bind_property_default(temporal_freeze_, false, freeze);
  connect(temporal_freeze_, &QCheckBox::clicked, this, [this, freeze](bool value) { if (!refreshing_) freeze(value); });
  layout->addWidget(keyed(temporal_freeze_, "temporal_shift.freeze"));
  temporal_freeze_at_ = field("Freeze At", "temporal_shift.freeze_at", -1000000, 1000000, 0, 1, 4);
  temporal_freeze_at_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.temporal_shift.freeze_at")));
  layout->addWidget(keyed(temporal_freeze_at_, "temporal_shift.freeze_at"));
  temporal_boundary_ = new QComboBox(temporal_shift_);
  temporal_boundary_->setObjectName(QStringLiteral("temporal_shift.boundary"));
  temporal_boundary_->setAccessibleName(QStringLiteral("Time boundary"));
  temporal_boundary_->addItems({QStringLiteral("Hold"), QStringLiteral("Loop"),
      QStringLiteral("Ping-pong"), QStringLiteral("Transparent")});
  temporal_boundary_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.temporal_shift.boundary")));
  auto submit = [this](core::TemporalBoundary value) {
    core::EffectProperties edit; edit.temporal_shift.emplace().boundary = value;
    apply_once(edit, "Set Temporal Shift Boundary");
  };
  bind_property_default(temporal_boundary_, core::TemporalBoundary::hold, submit);
  connect(temporal_boundary_, qOverload<int>(&QComboBox::currentIndexChanged), this,
      [this, submit](int index) { if (!refreshing_ && index >= 0) submit(core::TemporalBoundary(index)); });
  layout->addWidget(keyed(temporal_boundary_, "temporal_shift.boundary", QStringLiteral("Time boundary")));
  root->addWidget(temporal_shift_);
}

void AdvancedEffectControls::refresh_temporal_shift() {
  const bool visible = effect_ && effect_->type == core::EffectType::temporal_shift;
  temporal_shift_->setVisible(visible); if (!visible) return;
  const QSignalBlocker offset(temporal_offset_), boundary(temporal_boundary_), units(temporal_units_),
      crossfade(temporal_crossfade_), freeze(temporal_freeze_), freeze_at(temporal_freeze_at_);
  show_mixed(*temporal_offset_, [](const auto& e) { return e.temporal_shift.offset; });
  show_mixed(*temporal_crossfade_, [](const auto& e) { return e.temporal_shift.crossfade; });
  show_mixed(*temporal_freeze_, [](const auto& e) { return e.temporal_shift.freeze; });
  show_mixed(*temporal_freeze_at_, [](const auto& e) { return e.temporal_shift.freeze_at; });
  const auto entries = selected_intents();
  const auto unit = effect_->temporal_shift.units;
  const bool mixed_units = std::ranges::any_of(entries, [&](const auto* e) { return e->temporal_shift.units != unit; });
  set_combo_mixed(*temporal_units_, mixed_units, int(unit));
  const bool frames = unit == core::TemporalShiftUnits::frames;
  temporal_offset_->setSuffix(mixed_units ? QString() : frames ? QStringLiteral(" f") : QStringLiteral(" s"));
  temporal_offset_->setSingleStep(frames ? 1 : .01);
  temporal_offset_->setScrubModifierSteps(frames ? .1 : .001, frames ? 10 : .1);
  // Freeze At is a scene time in the same Units as Time Offset.
  temporal_freeze_at_->setSuffix(temporal_offset_->suffix());
  temporal_freeze_at_->setSingleStep(frames ? 1 : .01);
  temporal_freeze_at_->setScrubModifierSteps(frames ? .1 : .001, frames ? 10 : .1);
  const auto value = effect_->temporal_shift.boundary;
  const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->temporal_shift.boundary != value; });
  set_combo_mixed(*temporal_boundary_, mixed, int(value));
  refresh_animation_keys();
}

QWidget* AdvancedEffectControls::transform_number(const char* name,const char* label,
    double core::RasterTransformSettings::* member,std::optional<double> core::RasterTransformPatch::* patch,
    double low,double high,double scale) {
  const std::string property=std::string("transform.")+name;
  auto* control=field(label,property.c_str(),low*scale,high*scale,
      (core::RasterTransformSettings{}.*member)*scale,1,2);
  if (scale==100) control->setSuffix(QStringLiteral("%"));
  if (member==&core::RasterTransformSettings::rotation) control->setSuffix(QStringLiteral("°"));
  transform_numbers_.push_back({control,member,patch,scale});
  return keyed(control,property);
}

void AdvancedEffectControls::setup_transform(QVBoxLayout* root) {
  transform_controls_=new QWidget(this);
  transform_controls_->setObjectName(QStringLiteral("TransformEffectControls"));
  auto* layout=new QGridLayout(transform_controls_);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  layout->setColumnStretch(0,1); layout->setColumnStretch(1,1);
#define NUMBER(MEMBER,LABEL,LOW,HIGH,SCALE) transform_number(#MEMBER,LABEL,&core::RasterTransformSettings::MEMBER,&core::RasterTransformPatch::MEMBER,LOW,HIGH,SCALE)
  layout->addWidget(NUMBER(position_x,"Position X",-1.e6,1.e6,1),0,0);
  layout->addWidget(NUMBER(position_y,"Position Y",-1.e6,1.e6,1),0,1);
  layout->addWidget(NUMBER(rotation,"Rotation",-3600,3600,1),1,0);
  transform_link_=new MixedStateCheckBox(QStringLiteral("Link Scale"),transform_controls_);
  transform_link_->setObjectName(QStringLiteral("transform.uniform_scale"));
  transform_link_->setToolTip(QStringLiteral("Use Scale X for both axes. Unlink to restore independent Scale Y."));
  const auto link=[this](bool value) {
    core::EffectProperties edit; edit.transform.emplace().uniform_scale=value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit,"Link Transform Scale"); if (alive) refresh_transform();
  };
  bind_property_default(transform_link_,true,link);
  connect(transform_link_,&QCheckBox::clicked,this,[this,link](bool value) {if (!refreshing_) link(value);});
  layout->addWidget(keyed(transform_link_,"transform.uniform_scale"),1,1);
  layout->addWidget(NUMBER(scale_x,"Scale X",-100,100,100),2,0);
  layout->addWidget(NUMBER(scale_y,"Scale Y",-100,100,100),2,1);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Pivot"),transform_controls_),3,0,1,2);
  layout->addWidget(NUMBER(pivot_x,"Pivot X",-1.e6,1.e6,1),4,0);
  layout->addWidget(NUMBER(pivot_y,"Pivot Y",-1.e6,1.e6,1),4,1);
#undef NUMBER
  transform_edge_=new QComboBox(transform_controls_);
  transform_edge_->setObjectName(QStringLiteral("transform.edge"));
  transform_edge_->setAccessibleName(QStringLiteral("Edge Sampling"));
  transform_edge_->addItems({QStringLiteral("Transparent"),QStringLiteral("Clamp"),QStringLiteral("Repeat"),QStringLiteral("Mirror")});
  const auto edge=[this](core::RasterTransformEdge value) {
    core::EffectProperties edit; edit.transform.emplace().edge=value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit,"Set Transform Edge Sampling"); if (alive) refresh_transform();
  };
  bind_property_default(transform_edge_,core::RasterTransformEdge::transparent,edge);
  connect(transform_edge_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edge](int value) {
    if (!refreshing_ && value>=0) edge(core::RasterTransformEdge(value));
  });
  transform_wrap_=new MixedStateCheckBox(QStringLiteral("Wrap Pixels"),transform_controls_);
  transform_wrap_->setObjectName(QStringLiteral("transform.wrap"));
  transform_wrap_->setToolTip(QStringLiteral("Keep the original bounds and wrap pixels moved past one edge back in from the opposite edge. Overrides Edge Sampling."));
  const auto wrap=[this](bool value) {
    core::EffectProperties edit; edit.transform.emplace().wrap=value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit,"Set Transform Wrap Pixels"); if (alive) refresh_transform();
  };
  bind_property_default(transform_wrap_,false,wrap);
  connect(transform_wrap_,&QCheckBox::clicked,this,[this,wrap](bool value) {if (!refreshing_) wrap(value);});
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Edges"),transform_controls_),5,0,1,2);
  layout->addWidget(keyed(transform_wrap_,"transform.wrap"),6,0,1,2);
  layout->addWidget(keyed(transform_edge_,"transform.edge",QStringLiteral("Edge Sampling")),7,0,1,2);
  transform_resampling_=new QComboBox(transform_controls_);
  transform_resampling_->setObjectName(QStringLiteral("transform.resampling"));
  transform_resampling_->setAccessibleName(QStringLiteral("Resampling"));
  transform_resampling_->addItems({QStringLiteral("Nearest Neighbor"),QStringLiteral("Bilinear"),QStringLiteral("Bicubic (Mitchell)"),
                                   QStringLiteral("Catmull-Rom"),QStringLiteral("Lanczos")});
  const auto resampling=[this](core::PaintResampling value) {
    core::EffectProperties edit; edit.transform.emplace().resampling=value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit,"Set Transform Resampling"); if (alive) refresh_transform();
  };
  bind_property_default(transform_resampling_,core::PaintResampling::bilinear,resampling);
  connect(transform_resampling_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,resampling](int value) {
    if (!refreshing_ && value>=0) resampling(core::PaintResampling(value));
  });
  layout->addWidget(keyed(transform_resampling_,"transform.resampling",QStringLiteral("Resampling")),8,0,1,2);
  transform_anti_alias_=new MixedStateCheckBox(QStringLiteral("Anti-aliasing"),transform_controls_);
  transform_anti_alias_->setObjectName(QStringLiteral("transform.anti_alias"));
  transform_anti_alias_->setToolTip(QStringLiteral("Smooth the stair-steps along hard edges and tears, such as where a Field makes pixels jump apart. "
                                                   "Only those pixels take extra samples."));
  const auto anti_alias=[this](bool value) {
    core::EffectProperties edit; edit.transform.emplace().anti_alias=value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit,"Set Transform Anti-aliasing"); if (alive) refresh_transform();
  };
  bind_property_default(transform_anti_alias_,false,anti_alias);
  connect(transform_anti_alias_,&QCheckBox::clicked,this,[this,anti_alias](bool value) {if (!refreshing_) anti_alias(value);});
  layout->addWidget(keyed(transform_anti_alias_,"transform.anti_alias"),9,0,1,2);
  // Merge's settings come before the Transform controls, which move its Front.
  merge_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::merge;},
      [this](QWidget* parent){return new MergeEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
  fx_repeat_zone_.install(*root, *this, [](core::EffectType t) { return t == core::EffectType::fx_repeat; },
      [this](QWidget* parent) { return new FxGroupRepeatControls(editor_, selected_, changed_, previewed_, failed_, parent); });
  fx_switch_.install(*root, *this, [](core::EffectType t) { return t == core::EffectType::fx_switch; },
      [this](QWidget* parent) { return new FxSwitchControls(editor_, selected_, changed_, previewed_, failed_, parent); });
  root->addWidget(transform_controls_);
}

void AdvancedEffectControls::refresh_transform() {
  const bool visible=effect_ && (effect_->type==core::EffectType::transform || effect_->type==core::EffectType::merge);
  transform_controls_->setVisible(visible); if (!visible) return;
  const auto entries=selected_intents();
  const bool linked=!entries.empty() && std::ranges::all_of(entries,[](const auto* e) {return e->transform.uniform_scale;});
  for (const auto& number:transform_numbers_) {
    const bool y=number.member==&core::RasterTransformSettings::scale_y;
    show_mixed(*number.control,[&](const auto& e) {
      return (y && linked ? e.transform.scale_x : e.transform.*number.member)*number.scale;
    });
    number.control->setEnabled(!y || !linked);
  }
  show_mixed(*transform_link_,[](const auto& e) {return e.transform.uniform_scale;});
  const auto edge=entries.empty()?effect_->transform.edge:entries.front()->transform.edge;
  const bool mixed=std::ranges::any_of(entries,[&](const auto* e) {return e->transform.edge!=edge;});
  set_combo_mixed(*transform_edge_,mixed,int(edge));
  const auto resampling=entries.empty()?effect_->transform.resampling:entries.front()->transform.resampling;
  set_combo_mixed(*transform_resampling_,std::ranges::any_of(entries,[&](const auto* e) {
    return e->transform.resampling!=resampling;}),int(resampling));
  show_mixed(*transform_wrap_,[](const auto& e) {return e.transform.wrap;});
  show_mixed(*transform_anti_alias_,[](const auto& e) {return e.transform.anti_alias;});
  // Wrap always samples Repeat inside the incoming bounds, so Edge Sampling is inert.
  transform_edge_->setEnabled(!(entries.empty() ? effect_->transform.wrap :
      std::ranges::all_of(entries,[](const auto* e) {return e->transform.wrap;})));
  refresh_animation_keys();
}

void AdvancedEffectControls::setup_fx_groups(QVBoxLayout* root) {
  group_behavior_controls_ = new QWidget(this);
  group_behavior_controls_->setObjectName(QStringLiteral("EffectGroupBehavior"));
  auto* layout = new QVBoxLayout(group_behavior_controls_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  root->addWidget(group_behavior_controls_);
  fx_group_controls_ = new QWidget(this);
  auto* form = new QVBoxLayout(fx_group_controls_);
  form->setContentsMargins(0, 0, 0, 0);
  form->setSpacing(5);
  group_title_ = new AttributeGroupTitle(QStringLiteral("Group"), fx_group_controls_);
  form->addWidget(group_title_);
  group_name_ = new QLineEdit(fx_group_controls_);
  group_name_->setObjectName("EffectGroupName");
  group_name_->setAccessibleName("FX group name");
  initialize_property(group_name_, QStringLiteral("FX Group"));
  bind_property_reset(group_name_, [this] {
    apply_once({.group_name = "FX Group"}, "Reset FX Group Name");
  });
  form->addWidget(group_name_);
  group_input_ = new QComboBox(fx_group_controls_);
  group_input_->setObjectName("EffectGroupInput");
  group_input_->setAccessibleName("FX group input");
  group_input_->addItems({QStringLiteral("Parent input"), QStringLiteral("Previous result"), QStringLiteral("Object original")});
  group_input_->setToolTip(QStringLiteral("Parent input: image entering the containing group. Previous result: the local accumulated image. Object original: styled appearance before this FX stack."));
  initialize_property(group_input_, 0);
  form->addWidget(keyed(group_input_, "group_input", QStringLiteral("Input")));
  group_composition_ = new QComboBox(fx_group_controls_);
  group_composition_->setObjectName("EffectGroupComposition");
  group_composition_->setAccessibleName("FX group composition");
  group_composition_->addItems({QStringLiteral("Composite branch"), QStringLiteral("Replace / process")});
  group_composition_->setToolTip(QStringLiteral("With Parent input or Object original, Replace changes only the visible source and keeps earlier independent branches behind it. With Previous result, Replace processes the combined image. Blend modes apply only to Composite branch."));
  initialize_property(group_composition_, 0);
  form->addWidget(keyed(group_composition_, "group_composition", QStringLiteral("Composition")));
  group_opacity_ = field("Group Opacity", "EffectGroupOpacity", 0, 100, 100, 1);
  form->addWidget(keyed(group_opacity_, "group_opacity"));
  fx_group_repeat_.install(*form, *fx_group_controls_, [](core::EffectType t) { return t == core::EffectType::group; },
      [this](QWidget* parent) { return new FxGroupRepeatControls(editor_, selected_, changed_, previewed_, failed_, parent); });
  auto* ungroup = new QPushButton(QStringLiteral("Ungroup"), fx_group_controls_);
  ungroup->setObjectName("EffectUngroup");
  ungroup_ = ungroup;
  form->addWidget(ungroup, 0, Qt::AlignLeft);
  edit_fx_graph_ = new QPushButton(QStringLiteral("Edit Graph"), fx_group_controls_);
  edit_fx_graph_->setObjectName("EffectEditFxGraph");
  edit_fx_graph_->setAccessibleName(QStringLiteral("Edit FX Graph"));
  bind_attribute_help(edit_fx_graph_, QStringLiteral("EditFxGraph"));
  form->addWidget(edit_fx_graph_, 0, Qt::AlignLeft);
  connect(edit_fx_graph_, &QPushButton::clicked, this, [this] {
    if (!effect_ || effect_->type != core::EffectType::fx_graph) return;
    const auto targets = selected_(core::EffectType::fx_graph);
    const auto target = std::ranges::find(targets, effect_->id, &core::EffectSelection::effect);
    if (target == targets.end() || !node_graph_navigation()) return;
    node_graph_navigation()(core::NodeGraphRef{target->definition, target->effect}, std::nullopt);
  });
  fx_graph_controls_ = new FxGraphControls(editor_, [this] {
    // The FX Graph this card shows first, then the other selected ones.
    auto targets = selected_(core::EffectType::fx_graph);
    if (effect_)
      if (const auto at = std::ranges::find(targets, effect_->id, &core::EffectSelection::effect); at != targets.end())
        std::rotate(targets.begin(), at, at + 1);
    return targets;
  }, changed_, failed_, fx_group_controls_);
  form->addWidget(fx_graph_controls_);
  layout->addWidget(fx_group_controls_);
  effect_output_ = new QComboBox(this);
  effect_output_->setObjectName("EffectOutput");
  effect_output_->setAccessibleName("Glow and shadow output");
  effect_output_->addItems({QStringLiteral("Source + effect"), QStringLiteral("Effect only")});
  initialize_property(effect_output_, 0);
  layout->addWidget(keyed(effect_output_, "effect_only", QStringLiteral("Output")));
  setup_wrap_edges(layout);
  group_membership_ = new QComboBox(this);
  group_membership_->setObjectName("EffectGroupMembership");
  group_membership_->setAccessibleName("Move effect into group");
  initialize_property(group_membership_, 0);
  layout->addWidget(group_membership_);
  connect(group_input_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (!refreshing_ && index >= 0) apply_once({.group_input = static_cast<core::EffectGroupInput>(index)}, "Set FX Group Input");
  });
  connect(group_composition_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (!refreshing_ && index >= 0) apply_once({.group_composition = index == 0 ?
        core::EffectGroupComposition::composite_branch : core::EffectGroupComposition::replace}, "Set FX Group Composition");
  });
  connect(effect_output_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (!refreshing_ && index >= 0) apply_once({.effect_only = index == 1}, "Set Effect Output");
  });
  connect(group_name_, &QLineEdit::editingFinished, this, [this] {
    if (!refreshing_ && group_name_->isModified()) {
      group_name_->setModified(false);
      apply_once({.group_name = group_name_->text().toStdString()}, "Rename FX Group");
    }
  });
  connect(group_membership_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    std::optional<core::Uuid> group;
    const auto id = group_membership_->itemData(index).toString();
    if (!id.isEmpty()) group = core::Uuid{id.toStdString()};
    apply_once({.group = group}, "Move Effect Into Group");
  });
  connect(ungroup, &QPushButton::clicked, this, [this] {
    if (!effect_) return;
    const auto targets = selected_(core::EffectType::group);
    const auto result = editor_.effects.ungroup_effects(targets);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    changed_();
  });
}

void AdvancedEffectControls::refresh_fx_groups() {
  const bool graph = effect_ && effect_->type == core::EffectType::fx_graph;
  const bool group = effect_ && (effect_->type == core::EffectType::group || graph);
  blend_->setVisible(!effect_ || effect_->type != core::EffectType::mask);
  fx_group_controls_->setVisible(group);
  group_title_->setText(graph ? QStringLiteral("Graph") : QStringLiteral("Group"));
  edit_fx_graph_->setVisible(graph);
  fx_graph_controls_->setVisible(graph);
  if (graph) fx_graph_controls_->refresh();
  ungroup_->setVisible(!graph);
  // Reset returns an FX Graph to Replace (its Output is the result), a group to Composite.
  bind_combo_default(group_composition_, graph ? 1 : 0);
  effect_output_->setVisible(effect_ && core::effect_category(effect_->type) == core::EffectCategory::light_and_shadow);
  if (!effect_) { group_membership_->setVisible(false); return; }
  // FX Graph members belong to their graph; their nodes place them.
  const auto* listed = editor_.session.document().effects.effect_entries(
      selected_(effect_->type).empty() ? core::Uuid{} : selected_(effect_->type).front().definition);
  group_membership_->setVisible(!listed || !core::fx_graph_container_of(*listed, *effect_));
  const auto entries = selected_intents();
  blend_->setEnabled(!group || !std::ranges::all_of(entries, [](const auto* value) {
    return value->group_composition == core::EffectGroupComposition::replace;
  }));
  const auto mixed = [&](auto member) {
    return std::ranges::any_of(entries, [&](const auto* value) { return value->*member != (*effect_).*member; });
  };
  group_input_->setCurrentIndex(mixed(&core::EffectEntry::group_input) ? -1 : static_cast<int>(effect_->group_input));
  group_composition_->setCurrentIndex(mixed(&core::EffectEntry::group_composition) ? -1 :
      effect_->group_composition == core::EffectGroupComposition::composite_branch ? 0 : 1);
  effect_output_->setCurrentIndex(mixed(&core::EffectEntry::effect_only) ? -1 : effect_->effect_only ? 1 : 0);
  for (auto* combo : {group_input_, group_composition_, effect_output_}) {
    combo->setPlaceholderText(QString(QChar(0x2014)));
    combo->setProperty("vectoMixed", combo->currentIndex() < 0);
  }
  group_name_->setText(mixed(&core::EffectEntry::group_name) ? QString{} : QString::fromStdString(effect_->group_name));
  group_name_->setPlaceholderText(QString(QChar(0x2014)));
  group_opacity_->setValue(effect_->group_opacity * 100);
  show_mixed(*group_opacity_, [](const auto& value) { return value.group_opacity; }, 100);
  group_membership_->clear();
  group_membership_->addItem(QStringLiteral("Outside groups"), QString{});
  const auto targets = selected_(effect_->type);
  if (targets.empty()) return;
  const bool same_definition = std::ranges::all_of(targets, [&](const auto& target) {
    return target.definition == targets.front().definition;
  });
  group_membership_->setEnabled(same_definition);
  if (const auto* effects = editor_.session.document().effects.effect_entries(targets.front().definition))
    for (const auto& value : *effects) if (core::effect_container(value.type) &&
        std::ranges::none_of(targets, [&](const auto& target) {
          return value.id == target.effect || core::effect_descends_from(*effects, value.id, target.effect);
        }))
      group_membership_->addItem(value.type == core::EffectType::mask ? mask_row_label(editor_.session.displayed_document(), targets.front().definition, value) : QString::fromStdString(value.group_name), QString::fromStdString(value.id.text()));
  group_membership_->setCurrentIndex(mixed(&core::EffectEntry::group) ? -1 :
      group_membership_->findData(effect_->group ? QString::fromStdString(effect_->group->text()) : QString{}));
}

}  // namespace vecto::ui::windows
