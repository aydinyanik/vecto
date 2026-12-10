#include "slice003_controls.hpp"
#include "attribute_help.hpp"
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/reference_animation.hpp"

namespace vecto::ui::windows {

Slice003Controls::Slice003Controls(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void(QString)> failed, QWidget* parent,
                 std::function<void()> preview,
                 std::function<std::optional<core::Uuid>(QPoint)> object_at, bool staged)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("deformerAttributes"));
  setAccessibleName(QStringLiteral("Geometric deformer Attributes"));
  const auto advanced = [this](QString label, std::string_view id, double initial, QWidget* parent = nullptr) {
    advanced_fields_.push_back({std::string(id), spin(std::move(label), id, initial, parent)});
  };
  const auto connect_noise_choice = [this](QComboBox* choice, std::string_view property) {
    bind_default(choice, property);
    connect(choice, &QComboBox::currentIndexChanged, this, [this, choice, property](int index) {
      if (!refreshing_ && index >= 0)
        apply({std::string(property), choice->itemData(index).toString().toStdString()});
    });
  };
  const auto connect_check = [this](QCheckBox* check, std::string_view property) {
    bind_default(check, property);
    connect(check, &QCheckBox::checkStateChanged, this, [this, check, property](Qt::CheckState state) {
      if (!refreshing_ && state != Qt::PartiallyChecked)
        apply({std::string(property), check->isChecked()});
    });
  };
  // Construction runs in four stages; a staged panel builds them in idle units
  // and refresh() builds any still pending.
  stages_.add([=, this] {
    // Low-frequency groups start folded; their controls are created inside them.
    join_section_ = fold(QStringLiteral("Join Details"));
    mush_section_ = fold(QStringLiteral("Delta Mush"));
    advanced_section_ = fold(QStringLiteral("Advanced"));
    cage_section_ = fold(QStringLiteral("Cage"));
    enabled_ = new MixedStateCheckBox(QStringLiteral("Enabled (bypass when off)"), this);
    enabled_->setObjectName(QStringLiteral("bendEnabled"));
    enabled_->setTristate(true);
    affects_label_ = new QLabel(QStringLiteral("Affects"), this);
    affects_label_->setObjectName(QStringLiteral("deformerTargetsLabel"));
    affects_label_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    targets_ = new QComboBox(this);
    targets_->setObjectName(QStringLiteral("deformerTargets"));
    targets_->addItem(QStringLiteral("Geometry"), QStringLiteral("geometry"));
    targets_->addItem(QStringLiteral("Material"), QStringLiteral("material"));
    targets_->addItem(QStringLiteral("Geometry + Material"),
                      QStringLiteral("geometry-and-material"));
    targets_->setAccessibleName(QStringLiteral("Deformer Targets"));
    affects_label_->setBuddy(targets_);
    axis_ = new QComboBox(this);
    axis_->setObjectName(QStringLiteral("bendAxis"));
    axis_->addItem(QStringLiteral("Horizontal"), QStringLiteral("horizontal"));
    axis_->addItem(QStringLiteral("Vertical"), QStringLiteral("vertical"));
    axis_->setAccessibleName(QStringLiteral("Bend or Taper axis"));
    mode_ = new QComboBox(this);
    mode_->setObjectName(QStringLiteral("bendMode"));
    mode_->addItem(QStringLiteral("Limited"), QStringLiteral("limited"));
    mode_->addItem(QStringLiteral("Unlimited"), QStringLiteral("unlimited"));
    mode_->setAccessibleName(QStringLiteral("Bend mode"));
    space_mode_ = new QComboBox(this);
    space_mode_->setObjectName(QStringLiteral("deformerSpaceMode"));
    for (const auto& [label, value] : std::array<std::pair<const char*, const char*>, 4>{{
             {"Along Curve (Geometry only)", "along-curve"}, {"Linear", "field-2d"},
             {"Radial", "radial"}, {"Angular", "angular"}}})
      space_mode_->addItem(QString::fromUtf8(label), QString::fromLatin1(value));
    space_mode_->setAccessibleName(QStringLiteral("Wave space"));
    bind_attribute_help(space_mode_, QString::fromUtf8(core::kDeformerSpaceMode.data(), core::kDeformerSpaceMode.size()));
    envelope_mode_ = new EnvelopeCoordinateRow(editor_, changed_, failed_, this);
    strength_ = spin(QStringLiteral("Strength"), core::kBendStrength, 0.0);
    width_ = spin(QStringLiteral("Cage W"), core::kBendWidth, 320.0, cage_section_->content());
    height_ = spin(QStringLiteral("Cage H"), core::kBendHeight, 240.0, cage_section_->content());
    start_ = spin(QStringLiteral("Start"), core::kBendStart, 0.0);
    end_ = spin(QStringLiteral("End"), core::kBendEnd, 1.0);
    amplitude_ = spin(QStringLiteral("Amplitude"), core::kDeformerAmplitude, 24.0);
    frequency_ = spin(QStringLiteral("Frequency"), core::kDeformerFrequency, 3.0);
    phase_ = spin(QStringLiteral("Phase"), core::kDeformerPhase, 0.0);
    amount_ = spin(QStringLiteral("Amount"), core::kDeformerAmount, 50.0);
    static constexpr std::array<const char*, 8> corner_labels{
        "TL X", "TL Y", "TR X", "TR Y", "BR X", "BR Y", "BL X", "BL Y"};
    for (std::size_t index = 0; index < core::kEnvelopeCornerProperties.size(); ++index)
      advanced(QString::fromLatin1(corner_labels[index]), core::kEnvelopeCornerProperties[index], index == 2 || index == 4 || index == 5 || index == 7 ? 1.0 : 0.0);
    envelope_mode_->bind_corners({number_for(core::kEnvelopeCornerProperties[0]), number_for(core::kEnvelopeCornerProperties[1]),
        number_for(core::kEnvelopeCornerProperties[2]), number_for(core::kEnvelopeCornerProperties[3]),
        number_for(core::kEnvelopeCornerProperties[4]), number_for(core::kEnvelopeCornerProperties[5]),
        number_for(core::kEnvelopeCornerProperties[6]), number_for(core::kEnvelopeCornerProperties[7])});
    advanced(QStringLiteral("Horizontal"), core::kPerspectiveHorizontal, 0.0);
    advanced(QStringLiteral("Vertical"), core::kPerspectiveVertical, 0.0);
    advanced(QStringLiteral("Columns"), core::kWarpColumns, 4.0);
    advanced(QStringLiteral("Rows"), core::kWarpRows, 4.0);
    advanced(QStringLiteral("Strength"), core::kNoiseStrength, 20.0);
    advanced(QStringLiteral("Offset"), core::kNoiseOffset, 0.0);
    advanced(QStringLiteral("Angle"), core::kNoiseAngle, 0.0);
    advanced(QStringLiteral("Iterations"), core::kNoiseIterations, 1.0);
    advanced(QStringLiteral("Offset"), core::kSplineOffset, 0.0);
    advanced(QStringLiteral("Normal Offset"), core::kSplineNormalOffset, 0.0);
    spline_scale_ = spin(QStringLiteral("Scale"), core::kSplineScale, 1.0);
    spline_rotation_ = spin(QStringLiteral("Rotate"), core::kSplineRotation, 0.0);
    spline_tabs_ = new NodeProfileTabs(editor_, {
        {"spline-scale", QStringLiteral("Scale"), QStringLiteral("X: progress along the source. Y: multiplier of global Scale. A flat curve at 1 uses the same scale everywhere."), spline_scale_},
        {"spline-rotation", QStringLiteral("Rotation"), QStringLiteral("X: progress along the source. Y: multiplier of global Rotate. A flat curve at 1 uses the same rotation everywhere."), spline_rotation_}},
        QStringLiteral("SplineRemapTabs"), changed_, failed_, this, preview);
    advanced(QStringLiteral("Offset"), core::kCurlOffset, 0.0);
    advanced(QStringLiteral("Coil"), core::kCurlCoil, 0.0);
    advanced(QStringLiteral("Curl Amount"), core::kCurlAmount, 1.0);
    advanced_fields_.back().second->editor()->setToolTip(QStringLiteral(
        "Signed curl strength: -1 reverses the curl, 0 leaves the source uncurled, 1 is full curl. "
        "A Value Field can vary this per branch; connected branches inherit their junction rotation."));
    advanced_fields_.back().second->editor()->setAccessibleName(QStringLiteral("Curl Amount"));
    advanced(QStringLiteral("Center X"), core::kRadialCenterX, 0.5);
    advanced(QStringLiteral("Center Y"), core::kRadialCenterY, 0.5);
    advanced(QStringLiteral("Radius"), core::kRadialRadius, 0.5);
    advanced(QStringLiteral("Strength"), core::kInversionStrength, 1.0);
    advanced(QStringLiteral("Center Limit"), core::kInversionCenterLimit, 0.05, advanced_section_->content());
    advanced_fields_.back().second->setToolTip(QStringLiteral(
        "Fraction of the inversion radius softened around the center to keep the result finite. "
        "Outside this core, Strength 1 uses exact circle inversion."));
    static constexpr std::array<const char*, 10> mobius_labels{
        "A Real", "A Imag", "B Real", "B Imag", "C Real", "C Imag", "D Real", "D Imag",
        "Strength", "Pole Limit"};
    const core::MobiusIntent mobius_defaults;
    for (std::size_t i = 0; i < core::kMobiusProperties.size(); ++i) {
      const double initial = i < 8 ? (i % 2 == 0 ? mobius_defaults.coefficients[i / 2].x
                                                 : mobius_defaults.coefficients[i / 2].y)
          : i == 8 ? mobius_defaults.strength : mobius_defaults.pole_limit;
      advanced(QString::fromLatin1(mobius_labels[i]), core::kMobiusProperties[i], initial,
               core::kMobiusProperties[i] == core::kMobiusPoleLimit ? advanced_section_->content() : nullptr);
      auto* numeric = advanced_fields_.back().second;
      auto* field = numeric->editor();
      field->setKeyboardTracking(false);
      const auto help = i < 8 ? QStringLiteral(
          "Complex coefficients of w = (az + b) / (cz + d). The cage center is z = 0; "
          "one unit is half the shorter cage dimension. X is real and Y is imaginary.")
          : i == 8 ? QStringLiteral("Blend between the source and the Möbius transformation.")
          : QStringLiteral("Radius around the pole, in complex units, using a finite linear continuation. "
                           "Outside this disk, Strength 1 uses the exact Möbius transformation.");
      numeric->setToolTip(help); field->setAccessibleDescription(help);
    }
    static constexpr std::array<const char*, 6> julia_labels{
        "C Real", "C Imag", "Strength", "Falloff", "Scale", "Detail"};
    static constexpr std::array<const char*, 6> julia_help{
        "Real part of c in z = z² + c. The cage center is z = 0; X is real and Y is imaginary.",
        "Imaginary part of c in z = z² + c. Change either component to reshape the Julia field.",
        "Pull toward the smoothed Julia boundary. Negative values push away. Maximum travel is this fraction of half the shorter cage side.",
        "Distance over which the warp fades, measured in Julia field units.",
        "Size of the Julia field relative to the cage. At Scale 1 the shorter cage side spans three complex units.",
        "Continuous detail from 1 to 8. A smoothed distance lattice and fixed 24-iteration limit keep fine fractal detail bounded."};
    core::BendIntent julia_defaults; julia_defaults.kind = core::DeformerKind::julia;
    for (std::size_t i = 0; i < core::kJuliaProperties.size(); ++i) {
      core::visit_julia_parameter(julia_defaults, core::kJuliaProperties[i],
          [&](double initial, double, double) {
            advanced(QString::fromLatin1(julia_labels[i]), core::kJuliaProperties[i], initial);
            return true;
          });
      auto* numeric = advanced_fields_.back().second;
      auto* field = numeric->editor();
      field->setKeyboardTracking(false);
      const auto help = QString::fromUtf8(julia_help[i]);
      numeric->setToolTip(help); field->setAccessibleDescription(help);
    }
    radial_scale_ = spin(QStringLiteral("Scale"), core::kRadialScale, 0.0);
    advanced(QStringLiteral("Scale"), core::kStrokeWidthScale, 1.0);
    auto* stroke_scale = advanced_fields_.back().second->editor();
    stroke_scale->setToolTip(QStringLiteral("Stroke width multiplier: 1 keeps the original width. Fields vary the scale along each curve."));
    stroke_scale->setAccessibleDescription(stroke_scale->toolTip());
  });
  stages_.add([=, this] {
#include "grid_snap_controls_setup.inc"
#include "inflate_controls_setup.inc"
#include "angle_snap_controls_setup.inc"
    static constexpr std::array<const char*, 4> spirograph_labels{
        "Travel Length", "Cycle Length", "Amplitude", "Path Offset"};
    static constexpr std::array<const char*, 4> spirograph_help{
        "Distance to trace along each child contour, in modifier-local document units. Closed contours loop; open contours travel back and forth.",
        "Rolling wheel circumference (radius = Cycle Length / 2π), and travel distance for one F-curve cycle. Without Rotating Pen, this is the wave cycle length.",
        "Pen distance from the wheel center, multiplied by the F-curve. A flat profile at 1 gives classic constant-radius rolling.",
        "Offset of the guide in modifier-local document units. Positive moves outward, negative inward. On open curves, positive is to the right along the source."};
    core::BendIntent spirograph_defaults; spirograph_defaults.kind = core::DeformerKind::spirograph;
    for (std::size_t i = 0; i < core::kSpirographProperties.size(); ++i) {
      core::visit_spirograph_parameter(spirograph_defaults, core::kSpirographProperties[i],
          [&](double initial, double, double) {
            advanced(QString::fromLatin1(spirograph_labels[i]), core::kSpirographProperties[i], initial);
            return true;
          });
      auto* numeric = advanced_fields_.back().second;
      auto* field = numeric->editor();
      field->setKeyboardTracking(false);
      const auto help = QString::fromUtf8(spirograph_help[i]);
      numeric->setToolTip(help); field->setAccessibleDescription(help);
    }
    spirograph_rotating_ = new MixedStateCheckBox(QStringLiteral("Rotating Pen"), this);
    spirograph_rotating_->setObjectName(QString::fromUtf8(core::kSpirographRotatingPen.data(), core::kSpirographRotatingPen.size()));
    spirograph_rotating_->setAccessibleName(QStringLiteral("Rotating Pen"));
    spirograph_rotating_->setToolTip(QStringLiteral("On: roll a wheel along the child track. Off: apply the F-curve as a sideways offset along the source."));
    radial_keys_.push_back(authored_property_key(editor_, std::string(core::kSpirographRotatingPen),
        changed_, failed_, spirograph_rotating_, this));
    spirograph_alignment_ = new QComboBox(this);
    spirograph_alignment_->setObjectName(QString::fromUtf8(core::kSpirographAlignment.data(), core::kSpirographAlignment.size()));
    spirograph_alignment_->setAccessibleName(QStringLiteral("Alignment"));
    spirograph_alignment_->setToolTip(QStringLiteral("Inside/outside places the rolling wheel on that side of the guide; Centered puts its center on the guide. Open curves use left/right for inside/outside. Applies with Rotating Pen."));
    for (const auto& option : std::array<std::pair<const char*, const char*>, 3>{{
        {"inside", "Inside"}, {"outside", "Outside"}, {"centered", "Centered"}}})
      spirograph_alignment_->addItem(QString::fromLatin1(option.second), QString::fromLatin1(option.first));
    radial_keys_.push_back(authored_property_key(editor_, std::string(core::kSpirographAlignment),
        changed_, failed_, spirograph_alignment_, this));
    const auto wave_choice = [this](std::string_view id, const QString& label, QLabel*& buddy,
                                    std::initializer_list<std::pair<const char*, const char*>> options) {
      auto* choice = new QComboBox(this);
      choice->setObjectName(QString::fromUtf8(id.data(), qsizetype(id.size())));
      choice->setAccessibleName(label);
      for (const auto& [value, text] : options)
        choice->addItem(QString::fromUtf8(text), QString::fromLatin1(value));
      buddy = new QLabel(label, this);
      buddy->setBuddy(choice);
      bind_attribute_help(choice);
      radial_keys_.push_back(authored_property_key(editor_, std::string(id), changed_, failed_, choice, this));
      return choice;
    };
    wave_waveform_ = wave_choice(core::kWaveWaveform, QStringLiteral("Waveform"), wave_waveform_label_,
        {{"sine", "Sine"}, {"triangle", "Triangle"}, {"square", "Square"},
         {"sawtooth", "Sawtooth"}, {"scallop", "Scallop"}, {"loop", "Loop"}});
    wave_bias_ = wave_choice(core::kWaveBias, QStringLiteral("Bias"), wave_bias_label_,
        {{"centered", "Centered"}, {"outward", "Outward"}, {"inward", "Inward"},
         {"alternating", "Alternating"}});
    core::BendIntent wave_defaults;
    wave_defaults.kind = core::DeformerKind::wave;
    for (const auto& [id, label] : std::array<std::pair<std::string_view, const char*>, 3>{{
             {core::kWaveSkew, "Skew"}, {core::kWaveRoundness, "Roundness"},
             {core::kWaveFullness, "Fullness"}}}) {
      core::visit_wave_parameter(wave_defaults, id, [&](double initial, double, double) {
        advanced(QString::fromUtf8(label), id, initial);
        return true;
      });
      advanced_fields_.back().second->editor()->setKeyboardTracking(false);
    }
    wave_whole_cycles_ = new MixedStateCheckBox(QStringLiteral("Whole Cycles"), this);
    wave_whole_cycles_->setObjectName(QString::fromUtf8(core::kWaveWholeCycles.data(), core::kWaveWholeCycles.size()));
    wave_whole_cycles_->setAccessibleName(QStringLiteral("Whole Cycles"));
    bind_attribute_help(wave_whole_cycles_);
    radial_keys_.push_back(authored_property_key(editor_, std::string(core::kWaveWholeCycles),
        changed_, failed_, wave_whole_cycles_, this));
    spirograph_tabs_ = new NodeProfileTabs(editor_, {{"spirograph-radius", QStringLiteral("Offset"),
        QStringLiteral("X: progress through one cycle (0–1). Y: offset / Amplitude (0–1). Matching endpoint values make a continuous repeating profile.")}},
        QStringLiteral("SpirographRadiusTabs"), changed_, failed_, this, preview);
    radial_rotation_ = spin(QStringLiteral("Rotation"), core::kRadialRotation, 0.0);
    const auto profile_help = QStringLiteral("X: distance / radius. Y: strength weight. Drag points and Bézier handles; double-click to add a point.");
    pinch_tabs_ = new NodeProfileTabs(editor_, {{"pinch-scale", QStringLiteral("Scale"), profile_help, radial_scale_},
        {"pinch-rotation", QStringLiteral("Rotation"), profile_help, radial_rotation_}},
        QStringLiteral("BulgePinchStrengthTabs"), changed_, failed_, this, preview);
  });
  stages_.add([=, this] {
    noise_controls_ = new NodeNoiseControls(editor_, changed_, preview, failed_, this);
    noise_remap_ = new NoiseRemapEditor(editor_, changed_, failed_, this, std::move(preview));
    noise_direction_ = new QComboBox(this);
    noise_direction_->setAccessibleName(QStringLiteral("Noise displacement direction"));
    noise_direction_->addItem(QStringLiteral("Normal to Contour"), QStringLiteral("normal"));
    noise_direction_->addItem(QStringLiteral("Fixed Angle"), QStringLiteral("angle"));
    spline_reference_ = reference_picker(core::kSplineReference, QStringLiteral("Spline"), object_at);
    rail_reference_ = reference_picker(core::kSplineRailReference, QStringLiteral("Rail"), object_at);
    spline_reference_label_ = new QLabel(QStringLiteral("Spline"), this); spline_reference_label_->setBuddy(spline_reference_);
    rail_reference_label_ = new QLabel(QStringLiteral("Rail"), this); rail_reference_label_->setBuddy(rail_reference_);
    spline_orient_ = new MixedStateCheckBox(QStringLiteral("Orient to Spline"), this);
    spline_reverse_ = new MixedStateCheckBox(QStringLiteral("Reverse"), this);
    spline_stretch_ = new MixedStateCheckBox(QStringLiteral("Stretch to Rail"), this);
    spline_stretch_->setToolTip(QStringLiteral("Fit the source top to the rail. Scale 1, Rotate 0 and Normal Offset 0 give an exact fit with flat remaps at 1."));
    spline_baseline_ = new MixedStateCheckBox(QStringLiteral("Align Baseline to Spline"), this);
    spline_baseline_->setToolTip(QStringLiteral("Place the bottom of the combined source bounds on the spline. When off, place its vertical center on the spline."));
    spline_fit_ = new QComboBox(this);
    spline_fit_->addItem(QStringLiteral("Keep Size"), QStringLiteral("keep-size"));
    spline_fit_->addItem(QStringLiteral("Stretch"), QStringLiteral("stretch"));
    spline_fit_->setAccessibleName(QStringLiteral("Spline size mode"));
    spline_fit_->setToolTip(QStringLiteral("Keep Size preserves source width along the spline. Stretch fits the width to Start–End. Stretch to Rail can still change height in either mode."));
    spline_boundary_ = new QComboBox(this);
    spline_boundary_->addItem(QStringLiteral("Extend"), QStringLiteral("extend"));
    spline_boundary_->addItem(QStringLiteral("Clamp"), QStringLiteral("clamp"));
    spline_boundary_->setAccessibleName(QStringLiteral("Spline start/end behavior"));
    spline_boundary_->setToolTip(QStringLiteral("Extend continues beyond reference ends along their tangents. Clamp clips at the guide ends and, when Stretch to Rail is on, the rail ends."));
    spline_fit_label_ = new QLabel(QStringLiteral("Size Mode"), this); spline_fit_label_->setBuddy(spline_fit_);
    spline_boundary_label_ = new QLabel(QStringLiteral("Start / End"), this); spline_boundary_label_->setBuddy(spline_boundary_);
    curl_start_ = new MixedStateCheckBox(QStringLiteral("Start Curl"), this);
    curl_network_ = new MixedStateCheckBox(QStringLiteral("Connected Network"), this);
    curl_network_->setAccessibleName(QStringLiteral("Connected Network"));
    curl_network_->setToolTip(QStringLiteral("Follow shared curve anchors as one branching network. The first curve start is the fixed root; range follows distance toward the farthest tip. Connections are cached. Closed/cyclic networks are not curled."));
    radial_keys_.push_back(authored_property_key(editor_, std::string(core::kCurlConnectedNetwork),
        changed_, failed_, curl_network_, this));
    curl_end_ = new MixedStateCheckBox(QStringLiteral("End Curl"), this);
    curl_start_flip_ = new MixedStateCheckBox(QStringLiteral("Flip Start"), this);
    curl_end_flip_ = new MixedStateCheckBox(QStringLiteral("Flip End"), this);
    curl_distribution_ = new QComboBox(this);
    curl_distribution_->setAccessibleName(QStringLiteral("Curl multiple curves distribution"));
    curl_distribution_->addItem(QStringLiteral("Simultaneous"), QStringLiteral("simultaneous"));
    curl_distribution_->addItem(QStringLiteral("Sequential"), QStringLiteral("sequential"));
    connect_noise_choice(noise_direction_, core::kNoiseDirection);
    connect_noise_choice(curl_distribution_, core::kCurlDistribution);
    connect_noise_choice(spirograph_alignment_, core::kSpirographAlignment);
    connect_noise_choice(wave_waveform_, core::kWaveWaveform);
    connect_noise_choice(wave_bias_, core::kWaveBias);
    connect_check(wave_whole_cycles_, core::kWaveWholeCycles);
    connect_noise_choice(spline_fit_, core::kSplineFitMode);
    connect_noise_choice(spline_boundary_, core::kSplineBoundaryMode);
    bind_default(spline_reference_, core::kSplineReference);
    bind_default(rail_reference_, core::kSplineRailReference);
    connect_check(spline_orient_, core::kSplineOrient);
    connect_check(spline_reverse_, core::kSplineReverse);
    connect_check(spline_stretch_, core::kSplineStretchToRail);
    connect_check(spline_baseline_, core::kSplineAlignBaseline);
    connect_check(spirograph_rotating_, core::kSpirographRotatingPen);
    connect_check(grid_snap_fuse_, core::kGridSnapFuse);
    connect_check(curl_start_, core::kCurlStartEnabled);
    connect_check(curl_network_, core::kCurlConnectedNetwork);
    connect_check(curl_end_, core::kCurlEndEnabled);
    connect_check(curl_start_flip_, core::kCurlStartFlip);
    connect_check(curl_end_flip_, core::kCurlEndFlip);
  });
  stages_.add([=, this] {
#include "slice_extend_controls_setup.inc"
    setup_fit_curve(object_at);
    setup_rig_mesh();
    rig_method_ = new RigBindingMethodControl(editor_, changed_, failed_, this);
    rig_bones_ = new RigBindingBoneControls(editor_, changed_, preview, failed_, this);
    {
      const core::RigBindingIntent defaults;
      const auto number = [&](QString label, std::string_view id, double initial, QString help,
                              QWidget* parent = nullptr) {
        auto* field = spin(std::move(label), id, initial, parent);
        advanced_fields_.emplace_back(std::string(id), field);
        field->setToolTip(help); field->editor()->setAccessibleDescription(help);
      };
      number(QStringLiteral("Influence"), core::kRigBindingInfluence, defaults.influence,
             QStringLiteral("Blend between the unbound artwork (0) and the artwork following its Bones (1)."));
      number(QStringLiteral("Start Width"), core::kRigBindingStartWidth, defaults.start_width,
             QStringLiteral("Width factor across the limb at the first Bone's pivot, tapering to End Width at the last tip."));
      number(QStringLiteral("End Width"), core::kRigBindingEndWidth, defaults.end_width,
             QStringLiteral("Width factor across the limb at the last Bone's tip."));
      auto* mush = mush_section_->content();
      rig_delta_mush_ = new MixedStateCheckBox(QStringLiteral("Delta Mush"), mush);
      rig_delta_mush_->setToolTip(QStringLiteral(
          "Smooth pinched or collapsing joints of the weighted artwork while keeping its detail. "
          "Paint where it applies with the Delta Mush entry of the Paint Bar."));
      radial_keys_.push_back(authored_property_key(editor_, std::string(core::kRigBindingDeltaMush), changed_, failed_,
                                                   rig_delta_mush_, this));
      connect_check(rig_delta_mush_, core::kRigBindingDeltaMush);
      number(QStringLiteral("Mush Amount"), core::kRigBindingMushAmount, defaults.mush_amount,
             QStringLiteral("Blend between plain weighted skinning (0) and the fully smoothed result (1)."), mush);
      number(QStringLiteral("Mush Radius"), core::kRigBindingMushRadius, defaults.mush_radius,
             QStringLiteral("How far the smoothing reaches across the artwork. Larger values smooth wider joints."), mush);
    }
    bind_default(fit_boundary_, core::kFitCurveBoundary);
    connect_check(fit_auto_cage_, core::kFitCurveAutoCage);

    bind_default(enabled_, core::kNodeEnabled);
    bind_default(axis_, core::kBendAxis);
    bind_default(mode_, core::kBendMode);
    bind_default(space_mode_, core::kDeformerSpaceMode);
    bind_default(targets_, core::kDeformerTargets);
    bind_property_reset(targets_, [this] {
      const auto result = editor_.deformers.reset_deformer_targets();
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { changed_(); refresh(); }
    });
    connect(enabled_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
      if (refreshing_ || state == Qt::PartiallyChecked) return;
      apply({std::string(core::kNodeEnabled), state == Qt::Checked});
    });
    connect(targets_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (refreshing_ || index < 0) return;
      apply({std::string(core::kDeformerTargets),
             targets_->itemData(index).toString().toStdString()});
    });
    connect(axis_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (refreshing_ || index < 0) return;
      apply({std::string(core::kBendAxis),
             axis_->itemData(index).toString().toStdString()});
    });
    connect(mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (refreshing_ || index < 0) return;
      apply({std::string(core::kBendMode),
             mode_->itemData(index).toString().toStdString()});
    });
    connect(space_mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (refreshing_ || index < 0) return;
      apply({std::string(core::kDeformerSpaceMode),
             space_mode_->itemData(index).toString().toStdString()});
    });
    build_layout();
  });
  if (!staged) stages_.finish();
}

Slice003Controls::~Slice003Controls() {
  // Native close can emit child focus/edit events from QWidget's destructor,
  // after our animation controllers and callbacks have already been retired.
  for (auto* field : fields_) {
    field->removeEventFilter(this);
    disconnect(field, nullptr, this, nullptr);
  }
}

void Slice003Controls::refresh() {
  stages_.finish();
  refreshing_ = true;
  auto descriptors = editor_.properties.common_properties();
  const auto descriptor = [&](std::string_view id) -> const core::PropertyDescriptor* {
    const auto found = std::ranges::find(descriptors, std::string(id),
                                         &core::PropertyDescriptor::id);
    return found == descriptors.end() ? nullptr : &*found;
  };
  const auto set_number = [&](vecto::ui::NumericField* numeric, std::string_view id) {
    auto* field = numeric->editor();
    numeric->setEnabled(descriptor(id) != nullptr);
    const auto* property = descriptor(id);
    const auto value = property && property->common_value
        ? std::get_if<double>(&*property->common_value) : nullptr;
    set_numeric_mixed(*field, property && property->mixed,
                      value ? std::optional{*value} : std::nullopt);
  };
  set_number(strength_, core::kBendStrength);
  if (strength_key_) strength_key_->refresh();
  for (auto* key : radial_keys_) key->refresh();
  set_number(radial_scale_, core::kRadialScale);
  set_number(radial_rotation_, core::kRadialRotation);
  pinch_tabs_->refresh();
  spirograph_tabs_->refresh();
  set_number(spline_scale_, core::kSplineScale);
  set_number(spline_rotation_, core::kSplineRotation);
  spline_tabs_->refresh();
  set_number(width_, core::kBendWidth);
  set_number(height_, core::kBendHeight);
  set_number(start_, core::kBendStart);
  set_number(end_, core::kBendEnd);
  set_number(amplitude_, core::kDeformerAmplitude);
  set_number(frequency_, core::kDeformerFrequency);
  set_number(phase_, core::kDeformerPhase);
  set_number(amount_, core::kDeformerAmount);
  // Before the corner values: the mode sets their precision and unit.
  envelope_mode_->refresh(descriptor(core::kEnvelopeCoordinateMode), descriptor(core::kEnvelopeInterpolation));
  for (const auto& [id, field] : advanced_fields_) {
    set_number(field, id);
    field->setVisible(descriptor(id) != nullptr);
  }
  const auto set_check = [&](QCheckBox* check, std::string_view id) {
    const auto* property = descriptor(id); check->setVisible(property != nullptr);
    check->setTristate(property && property->mixed);
    check->setCheckState(!property || property->mixed ? Qt::PartiallyChecked :
        std::get<bool>(*property->common_value) ? Qt::Checked : Qt::Unchecked);
  };
  refresh_reference(spline_reference_, descriptor(core::kSplineReference));
  refresh_reference(rail_reference_, descriptor(core::kSplineRailReference));
  set_check(spline_orient_, core::kSplineOrient);
  set_check(spline_reverse_, core::kSplineReverse);
  set_check(spline_stretch_, core::kSplineStretchToRail);
  set_check(spline_baseline_, core::kSplineAlignBaseline);
  set_check(spirograph_rotating_, core::kSpirographRotatingPen);
  set_check(wave_whole_cycles_, core::kWaveWholeCycles);
  set_check(grid_snap_fuse_, core::kGridSnapFuse);
  set_check(curl_start_, core::kCurlStartEnabled);
  set_check(curl_network_, core::kCurlConnectedNetwork);
  set_check(curl_end_, core::kCurlEndEnabled);
  set_check(curl_start_flip_, core::kCurlStartFlip);
  set_check(curl_end_flip_, core::kCurlEndFlip);
  set_check(rig_delta_mush_, core::kRigBindingDeltaMush);
  for (const auto& [id, field] : advanced_fields_)
    if (id == core::kRigBindingMushAmount || id == core::kRigBindingMushRadius)
      field->setEnabled(rig_delta_mush_->checkState() != Qt::Unchecked);
  refresh_reference(slice_cutters_, descriptor(core::kSliceExtendCutters));
  set_check(slice_symmetric_, core::kSliceExtendSymmetric);
  set_check(slice_reverse_, core::kSliceExtendReverse);
  set_check(slice_ends_, core::kSliceExtendEnds);
  set_check(slice_smooth_, core::kSliceExtendSmooth);
  refresh_reference(fit_boundary_, descriptor(core::kFitCurveBoundary));
  set_check(fit_auto_cage_, core::kFitCurveAutoCage);
  const auto set_choice = [&](QComboBox* choice, std::string_view id) {
    const auto* property = descriptor(id);
    choice->setVisible(property != nullptr);
    set_combo_choice(*choice, property);
  };
  set_choice(noise_direction_, core::kNoiseDirection);
  set_choice(curl_distribution_, core::kCurlDistribution);
  set_choice(spirograph_alignment_, core::kSpirographAlignment);
  set_choice(wave_waveform_, core::kWaveWaveform);
  set_choice(wave_bias_, core::kWaveBias);
  set_choice(spline_fit_, core::kSplineFitMode);
  set_choice(spline_boundary_, core::kSplineBoundaryMode);
  set_choice(space_mode_, core::kDeformerSpaceMode);
  set_choice(slice_overlap_, core::kSliceExtendOverlap);
  set_choice(rig_mesh_mode_, core::kRigMeshMode);
  set_choice(rig_engine_, core::kRigMeshEngine);
  const auto* targets = descriptor(core::kDeformerTargets);
  targets_->setVisible(targets != nullptr);
  set_combo_choice(*targets_, targets);
  const auto* axis = descriptor(core::kBendAxis);
  axis_->setEnabled(axis != nullptr);
  set_combo_choice(*axis_, axis);
  const auto* mode = descriptor(core::kBendMode);
  mode_->setEnabled(mode != nullptr);
  set_combo_choice(*mode_, mode);
  const bool unlimited = mode && !mode->mixed && mode->common_value &&
      std::get<std::string>(*mode->common_value) == "unlimited";
  start_->setEnabled(start_->isEnabled() && !unlimited);
  end_->setEnabled(end_->isEnabled() && !unlimited);
  const auto enabled_properties = editor_.properties.common_properties("node.enabled");
  const auto* enabled = enabled_properties.empty() ? nullptr : &enabled_properties.front();
  enabled_->setEnabled(enabled != nullptr);
  enabled_->setCheckState(!enabled || enabled->mixed ? Qt::PartiallyChecked :
      std::get<bool>(*enabled->common_value) ? Qt::Checked : Qt::Unchecked);
  enabled_->setVisible(false);  // Enabled/bypass belongs to the Basic tab.
  const auto* primary = editor_.session.inspected_selection().primary
      ? editor_.session.displayed_document().find_bend(*editor_.session.inspected_selection().primary) : nullptr;
  fit_mixed_selection_ = false;
  if (descriptor(core::kFitCurveBoundary)) for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* other = editor_.session.displayed_document().find_bend(id);
        other && other->kind != core::DeformerKind::fit_curve) {
      fit_mixed_selection_ = true;
      if (!primary || primary->kind == core::DeformerKind::fit_curve) primary = other;
      break;
    }
  const auto kind = primary ? primary->kind : core::DeformerKind::bend;
  const bool width_modifier = kind == core::DeformerKind::stroke_width ||
      kind == core::DeformerKind::grid_snap || kind == core::DeformerKind::inflate ||
      kind == core::DeformerKind::angle_snap || kind == core::DeformerKind::slice_extend;
  // A Rig Binding follows its Bones and an Along Curve Wave follows each contour:
  // neither has a cage.
  const bool along_curve_wave = kind == core::DeformerKind::wave && primary &&
      primary->space_mode == core::DeformerSpaceMode::along_curve;
  const bool cage = kind != core::DeformerKind::spirograph && kind != core::DeformerKind::spline &&
      kind != core::DeformerKind::rig_binding && !width_modifier && !along_curve_wave;
  width_->setVisible(cage);
  height_->setVisible(cage);
  fit_owns_cage_ = !fit_mixed_selection_ || width_->isHidden();
  targets_->setVisible(targets && !width_modifier);
  affects_label_->setVisible(targets && !width_modifier);
  const bool spline_resolved = primary && primary->spline &&
      core::is_curve_reference_source(editor_.session.document(),*primary->spline);
  const bool maps_material = primary &&
      core::deformer_has_material_point_map(*primary) &&
      (primary->kind != core::DeformerKind::spline || spline_resolved);
  QString target_help = maps_material
      ? QStringLiteral("Choose whether this deformer affects the silhouette, "
                       "object-bounds fill coordinates, or both.")
      : primary && primary->kind == core::DeformerKind::spline
          ? QStringLiteral("Material targeting requires a resolved Curve reference")
          : QString::fromStdString(primary
                ? std::string(core::deformer_material_mapping_reason(*primary))
                : std::string("Select a deformer"));
  if (targets)
    target_help += QStringLiteral(" Eligible: %1 of %2 selected.")
        .arg(targets->eligible).arg(targets->selected);
  targets_->setToolTip(target_help);
  targets_->setAccessibleDescription(target_help);
  if (auto* model = qobject_cast<QStandardItemModel*>(targets_->model())) {
    if (auto* material = model->item(1)) material->setEnabled(maps_material);
    if (auto* both = model->item(2)) both->setEnabled(maps_material);
  }
  const bool bend_kind = kind == core::DeformerKind::bend;
  const bool oscillating = kind == core::DeformerKind::wave;
  strength_->setVisible(bend_kind || kind == core::DeformerKind::twist);
  if (oscillating && primary) {
    // Whole Cycles only matters where contours close; Angular always uses whole
    // cycles. Sine and Loop have no corners or jumps to round; only Scallop has
    // arcs to fill out.
    wave_whole_cycles_->setVisible(!wave_whole_cycles_->isHidden() && along_curve_wave);
    const auto waveform = primary->wave.waveform;
    if (auto* roundness = number_for(core::kWaveRoundness))
      roundness->setVisible(waveform != core::WaveWaveform::sine && waveform != core::WaveWaveform::loop);
    if (auto* fullness = number_for(core::kWaveFullness))
      fullness->setVisible(waveform == core::WaveWaveform::scallop);
  }
  const bool field_wave = oscillating && primary &&
      primary->space_mode == core::DeformerSpaceMode::field_2d;
  axis_->setVisible(bend_kind || kind == core::DeformerKind::taper || field_wave);
  mode_->setVisible(bend_kind);
  space_mode_->setVisible(oscillating);
  const bool ranged = bend_kind || kind == core::DeformerKind::spline ||
                      kind == core::DeformerKind::curl;
  start_->setVisible(ranged);
  end_->setVisible(ranged);
  amplitude_->setVisible(oscillating);
  frequency_->setVisible(oscillating);
  phase_->setVisible(oscillating);
  amount_->setVisible(kind == core::DeformerKind::taper);
  if (primary && kind == core::DeformerKind::noise) {
    const auto set_noise_field_visible = [&](std::string_view id, bool visible) {
      const auto found = std::ranges::find_if(advanced_fields_,
          [&](const auto& entry) { return entry.first == id; });
      if (found != advanced_fields_.end()) found->second->setVisible(visible);
    };
    const bool curl = primary->noise.family == core::ScalarNoiseFamily::curl_flow;
    set_noise_field_visible(core::kNoiseAngle,
        !curl && primary->noise_direction_mode == core::NoiseDirection::angle);
    noise_direction_->setVisible(!curl);
  }
  noise_controls_->refresh();
  noise_remap_->refresh();
  rig_method_->refresh();
  rig_bones_->refresh();
  const bool uniform = std::ranges::all_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* bend = editor_.session.displayed_document().find_bend(id);
    return !bend || bend->kind == kind;
  });
  refresh_layout(kind, uniform);
  refreshing_ = false;
}

bool Slice003Controls::eventFilter(QObject* watched, QEvent* event) {
  const auto found = std::ranges::find(fields_, watched);
  if (found == fields_.end()) return QWidget::eventFilter(watched, event);
  if (event->type() == QEvent::FocusIn && !editor_.session.transaction_active()) {
    auto* field = qobject_cast<QDoubleSpinBox*>(watched);
    if (field && field->property("vectoMixed").toBool()) {
      refreshing_ = true;
      field->setSpecialValueText(QString{});
      field->setValue(field == end_->editor() ? 1.0 : 0.0);
      field->setProperty("vectoMixed", false);
      refreshing_ = false;
    }
    // Mixed-value presentation is transient; only a value change starts an edit.
    // Restored popup focus must leave the completed command's history settled.
  } else if (event->type() == QEvent::FocusOut ||
             event->type() == QEvent::MouseButtonRelease) {
    finish();
  } else if (event->type() == QEvent::KeyPress &&
             static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    changed_();
    refresh();
    return true;
  }
  return QWidget::eventFilter(watched, event);
}

void Slice003Controls::bind_default(QWidget* field, std::string_view id) {
  if (field->objectName().isEmpty()) field->setObjectName(QString::fromUtf8(id));
  if (core::procedural_animation_property(id) || core::procedural_reference_property(id)) {
    auto* key = authored_property_key(editor_, std::string(id), changed_, failed_, field, this);
    key->setBeforeCommand([this] { finish(); });
    radial_keys_.push_back(key);
  }
  if (const auto value = deformer_choice_default(id)) {
    bind_property_default(field, *value, [this, id = std::string(id)](const auto& next) {
      apply({id, next});
      refresh();
    });
  }
}

vecto::ui::NumericField* Slice003Controls::spin(QString label, std::string_view id, double default_value,
                                               QWidget* parent) {
  const auto& definition = *core::find_property_definition(id);
  auto* numeric = new vecto::ui::NumericField(std::move(label), default_value, parent ? parent : this);
  auto* field = numeric->editor();
  field->setRange(definition.minimum, definition.maximum);
  field->setDecimals(definition.decimals);
  field->setSuffix(QString::fromUtf8(definition.unit.data(), static_cast<qsizetype>(definition.unit.size())));
  field->setSingleStep(definition.step); field->setScrubStep(definition.step);
  field->setScrubModifierSteps(definition.step / 10.0, definition.step * 10.0);
  field->setAccessibleName(QString::fromStdString(std::string(id)));
  field->setObjectName(QString::fromStdString(std::string(id)));
  field->installEventFilter(this);
  field->setEditingCanceledCallback([this] {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    changed_();
    refresh();
  });
  fields_.push_back(field);
  if (id == core::kBendStrength) {
    strength_key_ = authored_property_key(editor_, std::string(id), changed_,
                                            failed_, field, numeric);
    numeric->setLeadingWidget(strength_key_);
  }
  if ((id != core::kBendStrength && core::procedural_animation_property(id)) ||
      id.starts_with("radial.") || id.starts_with(core::kMobiusPrefix) ||
      id.starts_with(core::kJuliaPrefix) || id.starts_with(core::kSpirographPrefix) ||
      id.starts_with(core::kWavePrefix) || id.starts_with(core::kInflatePrefix) ||
      id.starts_with(core::kAngleSnapPrefix) ||
      id.starts_with(core::kGridSnapPrefix) || id == core::kStrokeWidthScale || id == core::kCurlAmount) {
    auto* key = authored_property_key(editor_, std::string(id), changed_, failed_, field, numeric);
    key->setBeforeCommand([this] { finish(); });
    numeric->setLeadingWidget(key); radial_keys_.push_back(key);
  }
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish(); });
  connect(field, &QDoubleSpinBox::valueChanged, this,
          [this, field, property = std::string(id)](double value) {
    if (refreshing_) return;
    if (!editor_.session.transaction_active() &&
        !editor_.session.begin_transaction("Deformer Attributes").ok) return;
    const double authored = field->displayDecimals() == 0 ? std::round(value) : value;
    const auto result = editor_.properties.stream_properties({{property, authored}});
    if (!result.ok) { failed_(QString::fromStdString(result.message)); refresh(); }
    else changed_();
  });
  return numeric;
}

void Slice003Controls::apply(core::PropertyEdit edit) {
  const auto result = editor_.properties.set_properties({std::move(edit)}, "Set Deformer Property");
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void Slice003Controls::finish() {
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  changed_();
}

ObjectReferencePicker* Slice003Controls::reference_picker(std::string_view property, QString label,
    const std::function<std::optional<core::Uuid>(QPoint)>& object_at) {
  auto* field = new ObjectReferencePicker({
      [this, property](std::optional<core::Uuid> reference) {
        if (refreshing_) return;
        if (editor_.session.transaction_active()) finish();
        apply({std::string(property), core::optional_reference_value(reference)});
        refresh();
      },
      [this](const core::Uuid& id) {
        return QString::fromStdString(std::string(editor_.session.document().name_of(id)));
      }, object_at}, this);
  field->setObjectName(QString::fromUtf8(property));
  field->setLabels(std::move(label), QStringLiteral("Unassigned"),
      QStringLiteral("Pick a Curve from the canvas or Object Manager, or drag its row here"),
      QStringLiteral("Clear reference"));
  return field;
}

void Slice003Controls::refresh_reference(ObjectReferencePicker* field, const core::PropertyDescriptor* value) {
  field->setVisible(value != nullptr);
  field->setEnabled(value != nullptr && value->eligible != 0);
  std::optional<core::Uuid> reference;
  if (value && !value->mixed && value->common_value) {
    const auto& id = std::get<std::string>(*value->common_value);
    if (!id.empty()) reference = core::Uuid{id};
  }
  field->setReference(std::move(reference));
  field->setMixed(value && value->mixed);
  // Different selected references must still be clearable in one edit.
  field->setClearWhenEmpty(value && value->mixed);
}

}  // namespace vecto::ui::windows
