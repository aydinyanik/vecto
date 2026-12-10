#include "noise_settings_control.hpp"

namespace vecto::ui::windows {

NoiseSettingsControl::NoiseSettingsControl(Callbacks callbacks, QWidget* parent, bool allow_curl_flow)
  : QWidget(parent), callbacks_(std::move(callbacks)), allow_curl_flow_(allow_curl_flow) {
  setObjectName(QStringLiteral("SharedNoiseSettings"));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* grid = new QGridLayout(this);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setHorizontalSpacing(8); grid->setVerticalSpacing(6);
  grid->setAlignment(Qt::AlignTop);
  grid->setColumnStretch(0, 1); grid->setColumnStretch(1, 1);

  auto* family_group = new QWidget(this);
  auto* family_row = new QHBoxLayout(family_group);
  family_row->setContentsMargins(0, 0, 0, 0); family_row->setSpacing(4);
  family_row->addWidget(new QLabel(QStringLiteral("Family"), family_group));
  family_ = new QComboBox(family_group);
  family_->setObjectName(QStringLiteral("NoiseFamily"));
  family_->setAccessibleName(QStringLiteral("Noise family"));
  family_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  const auto family = [&](QString text, core::ScalarNoiseFamily value) {
    family_->addItem(std::move(text), static_cast<int>(value));
  };
  family(QStringLiteral("Smooth FBM"), core::ScalarNoiseFamily::smooth_fbm);
  family(QStringLiteral("Perlin"), core::ScalarNoiseFamily::perlin);
  family(QStringLiteral("Simplex"), core::ScalarNoiseFamily::simplex);
  family(QStringLiteral("Gabor"), core::ScalarNoiseFamily::gabor);
  family(QStringLiteral("Turbulence"), core::ScalarNoiseFamily::turbulence);
  family(QStringLiteral("Ridged"), core::ScalarNoiseFamily::ridged);
  if(allow_curl_flow_)family(QStringLiteral("Curl Flow"), core::ScalarNoiseFamily::curl_flow);
  family(QStringLiteral("Cellular"), core::ScalarNoiseFamily::cellular);
  family("Phasor",core::ScalarNoiseFamily::phasor);family("White",core::ScalarNoiseFamily::white);
  family("Box",core::ScalarNoiseFamily::box);
  family("Spot / Sparse",core::ScalarNoiseFamily::sparse);family("Ripple",core::ScalarNoiseFamily::ripple);
  family("Scratches",core::ScalarNoiseFamily::scratches);family("Paper",core::ScalarNoiseFamily::paper);
  family("Stone",core::ScalarNoiseFamily::stone);family("Wave",core::ScalarNoiseFamily::wave);
  family_row->addWidget(family_, 1); grid->addWidget(family_group, 0, 0);
  groups_[family_]=family_group;

  seed_ = number(grid, 0, 1, QStringLiteral("Seed"), QStringLiteral("NoiseSeed"),
                 -2147483648.0, 2147483647.0, 0, 0.0);
  scale_ = number(grid, 1, 0, QStringLiteral("Scale"), QStringLiteral("NoiseScale"),
                   1.0 / core::kScalarNoiseMaxFrequency, 100.0, 6, 1.0 / 3.0);
  scale_->setSingleStep(.001); scale_->setScrubStep(.001);
  scale_->setScrubModifierSteps(.0001,.01);
  octaves_ = number(grid, 1, 1, QStringLiteral("Octaves"), QStringLiteral("NoiseOctaves"),
                    1.0, 8.0, 0, 4.0);
  offset_x_ = number(grid, 2, 0, "Offset X", "NoiseOffsetX", -1000000, 1000000, 3, 0);
  offset_y_ = number(grid, 2, 1, "Offset Y", "NoiseOffsetY", -1000000, 1000000, 3, 0);
  for (auto* field : {offset_x_,offset_y_})
    field->setToolTip("Move the pattern along its mapped axis, in noise lattice units; independent of the owner's transform");
  scale_x_ = number(grid, 3, 0, "Scale X", "NoiseScaleX", 1, 10000, 2, 100);
  scale_y_ = number(grid, 3, 1, "Scale Y", "NoiseScaleY", 1, 10000, 2, 100);
  for (auto* field : {scale_x_, scale_y_}) field->setSuffix(QStringLiteral(" %"));
  scale_x_->setToolTip("Stretch the pattern along its own X axis, as a percentage of Scale; turns with Rotation");
  scale_y_->setToolTip("Stretch the pattern along its own Y axis, as a percentage of Scale; turns with Rotation");
  rotation_ = number(grid, 4, 0, "Rotation", "NoiseRotation", -1000000, 1000000, 2, 0);
  rotation_->setSuffix(QString::fromUtf8("\u00b0"));
  rotation_->setToolTip("Turn the pattern clockwise around the mapping origin, in degrees");
  // Percent and degrees move one whole unit per step, not the fractional default.
  for (auto* field : {scale_x_, scale_y_, rotation_}) {
    field->setSingleStep(1.0); field->setScrubStep(1.0); field->setScrubModifierSteps(0.1, 10.0);
  }
  roughness_ = number(grid, 5, 0, QStringLiteral("Roughness"),
                      QStringLiteral("NoiseRoughness"), 0.0, 1.0, 3, 0.5);
  contrast_ = number(grid, 5, 1, QStringLiteral("Contrast"),
                     QStringLiteral("NoiseContrast"), 0.0, 4.0, 2,
                     core::ScalarNoiseSettings{}.contrast);
  contrast_->setToolTip(QStringLiteral("0 is flat, 1 is unchanged, 4 is maximum contrast"));

  output_group_ = combo(grid, 6, 0, QStringLiteral("Output"),
                        QStringLiteral("NoiseCellularOutput"), output_);
  const auto output = [&](QString text, core::ScalarNoiseCellularOutput value) {
    output_->addItem(std::move(text), static_cast<int>(value));
  };
  output(QStringLiteral("F1"), core::ScalarNoiseCellularOutput::f1);
  output(QStringLiteral("F2"), core::ScalarNoiseCellularOutput::f2);
  output(QStringLiteral("F2 − F1"), core::ScalarNoiseCellularOutput::f2_minus_f1);
  output(QStringLiteral("Smooth F1"), core::ScalarNoiseCellularOutput::smooth_f1);
  output(QStringLiteral("Cell Value"), core::ScalarNoiseCellularOutput::cell_value);
  output(QStringLiteral("Distance to Edge"), core::ScalarNoiseCellularOutput::distance_to_edge);
  output(QStringLiteral("N-Sphere Radius"), core::ScalarNoiseCellularOutput::n_sphere_radius);

  metric_group_ = combo(grid, 6, 1, QStringLiteral("Metric"),
                        QStringLiteral("NoiseCellularMetric"), metric_);
  const auto metric = [&](QString text, core::ScalarNoiseCellularMetric value) {
    metric_->addItem(std::move(text), static_cast<int>(value));
  };
  metric(QStringLiteral("Euclidean"), core::ScalarNoiseCellularMetric::euclidean);
  metric(QStringLiteral("Manhattan"), core::ScalarNoiseCellularMetric::manhattan);
  metric(QStringLiteral("Chebyshev"), core::ScalarNoiseCellularMetric::chebyshev);
  metric(QStringLiteral("Minkowski"), core::ScalarNoiseCellularMetric::minkowski);
  minkowski_ = number(grid, 7, 0, QStringLiteral("Power"),
                      QStringLiteral("NoiseMinkowskiExponent"), 1.0, 8.0, 2, 2.0);
  smoothness_ = number(grid, 7, 1, QStringLiteral("Smooth"),
                       QStringLiteral("NoiseCellularSmoothness"), 0.0, 1.0, 3, 0.25);
  gabor_bandwidth_ = number(grid, 6, 0, QStringLiteral("Bandwidth"),
                            QStringLiteral("NoiseGaborBandwidth"), 0.1, 1.0, 3, 0.5);
  gabor_frequency_ = number(grid, 6, 1, QStringLiteral("Frequency"),
                            QStringLiteral("NoiseGaborFrequency"), 0.0, 16.0, 3, 2.0);
  gabor_anisotropy_ = number(grid, 7, 0, QStringLiteral("Anisotropy"),
                             QStringLiteral("NoiseGaborAnisotropy"), 1.0, 8.0, 3, 1.0);
  gabor_angle_ = number(grid, 7, 1, QStringLiteral("Angle"),
                        QStringLiteral("NoiseGaborAngle"), -1000000.0,
                        1000000.0, 2, 0.0);
  phasor_normalization_=number(grid,8,0,"Normalization","NoisePhasorNormalization",0,1,3,.4);
  phasor_normalization_->setToolTip("0 retains soft blended waves; 1 fully normalizes the phase, sharpening weak cell transitions");
  phasor_phase_=number(grid,8,1,"Phase Offset","NoisePhasorPhase",-1000000,1000000,3,0);
  phasor_phase_->setToolTip("Wave phase in cycles; one unit is a complete cycle");
  box_softness_=number(grid,6,0,"Softness","NoiseBoxSoftness",0,1,3,0);
  box_softness_->setToolTip("0 keeps square block edges; higher values widen smooth transitions between blocks");
  ripple_spacing_=number(grid,6,0,"Ring Spacing","NoiseRippleSpacing",.05,4,3,.5);
  ripple_damping_=number(grid,6,1,"Damping","NoiseRippleDamping",0,8,3,1.5);
  ripple_phase_=number(grid,7,0,"Phase","NoiseRipplePhase",-1000000,1000000,3,0);
  ripple_spacing_->setToolTip("Distance between rings in the scaled noise domain");
  ripple_damping_->setToolTip("How quickly a ripple fades away from its center");
  ripple_phase_->setToolTip("Animate positive phase for outward waves; one unit is a complete cycle");
  spot_density_=number(grid,6,0,"Density","NoiseSpotDensity",0,1,3,.35);
  spot_radius_=number(grid,6,1,"Spot Size","NoiseSpotRadius",.01,1,3,.3);
  spot_softness_=number(grid,7,0,"Softness","NoiseSpotSoftness",0,1,3,.25);
  scratch_width_=number(grid,6,0,"Width","NoiseScratchWidth",.001,1,3,.02);
  scratch_waviness_=number(grid,6,1,"Waviness","NoiseScratchWaviness",0,2,3,.5);
  scratch_density_=number(grid,7,0,"Density","NoiseScratchDensity",0,1,3,1);
  scratch_width_->setToolTip("Scratch width in the scaled noise domain; finer octaves are proportionally thinner");
  scratch_density_->setToolTip("Fraction of cells that contain a scratch in each layer");
  stone_distortion_=number(grid,6,0,"Distortion","NoiseStoneDistortion",0,2,3,.4);
  stone_distortion_->setToolTip("How far the pattern is pushed along its own slope");
  wave_frequency_=number(grid,6,0,"Wave Frequency","NoiseWaveFrequency",0,16,3,1.5);
  wave_frequency_variation_=number(grid,6,1,"Variation","NoiseWaveFrequencyVariation",0,1,3,.6);
  wave_angle_=number(grid,7,0,"Angle","NoiseWaveAngle",-1000000,1000000,2,0);
  wave_angle_variation_=number(grid,7,1,"Angle Variation","NoiseWaveAngleVariation",0,1,3,.25);
  wave_phase_=number(grid,8,0,"Phase","NoiseWavePhase",-1000000,1000000,3,0);
  wave_frequency_->setToolTip("Wave cycles per noise cell");
  wave_frequency_variation_->setToolTip("0 gives every cell the same wavelength; 1 lets cells reach much longer waves");
  wave_angle_variation_->setToolTip("0 keeps all waves parallel to Angle; 1 allows any direction");
  wave_phase_->setToolTip("Animate to move the waves along their direction; one unit is a complete cycle");

  use_w_=new MixedStateCheckBox(QStringLiteral("3D Noise"),this);
  use_w_->setObjectName("NoiseUseW");use_w_->setAccessibleName("Enable noise evolution");
  use_w_->setToolTip("Enable Evolution and time-based noise animation");
  auto* w_switch_group=new QWidget(this);
  auto* w_switch_row=new QHBoxLayout(w_switch_group);
  w_switch_row->setContentsMargins(0,0,0,0); w_switch_row->addWidget(use_w_,1);
  groups_[use_w_]=w_switch_group; grid->addWidget(w_switch_group,9,0);
  const core::ScalarNoiseSettings defaults;
  settings_=defaults;
  bind_combo_default(family_, family_->findData(static_cast<int>(defaults.family)));
  bind_combo_default(output_, output_->findData(static_cast<int>(defaults.cellular_output)));
  bind_combo_default(metric_, metric_->findData(static_cast<int>(defaults.cellular_metric)));
  bind_check_default(use_w_, defaults.use_w);
  w_=number(grid,10,0,"Evolution","NoiseW",-1000000,1000000,3,defaults.w);
  w_->setToolTip("Starting point in the changing noise pattern; Speed adds evolution over timeline time");
  speed_=number(grid,10,1,"Speed","NoiseSpeed",-1000000,1000000,3,defaults.speed);
  speed_->setToolTip("Evolution units per second: positive moves forward, negative reverses, zero holds still");
  connect(use_w_,&QCheckBox::clicked,this,[this]{if(refreshing_||!begin())return;{
    const QScopedValueRollback guard(committing_mode_,true);changed_control_=use_w_;read_controls();refresh_visibility();emit_changed();}finish_number();});
  connect(family_, &QComboBox::activated, this, [this] { commit_combo(); });
  connect(output_, &QComboBox::activated, this, [this] { commit_combo(); });
  connect(metric_, &QComboBox::activated, this, [this] { commit_combo(); });
  combo(grid,9,1,"Mapping","NoiseMapping",mapping_);
  mapping_->addItem("Object Space",int(core::ScalarNoiseMapping::object_space));
  mapping_->addItem("Canvas",int(core::ScalarNoiseMapping::canvas));
  mapping_->addItem("Object Bounds",int(core::ScalarNoiseMapping::object_bounds));
  mapping_->setToolTip("Object Space: equal XY units following the owner. Canvas: document anchored. Object Bounds: fit each axis separately.");
  bind_combo_default(mapping_,0);connect(mapping_,&QComboBox::activated,this,[this]{commit_combo();});

  // Seamless replaces Mapping for owners inside a Pattern; consumers show it then.
  seamless_ = new MixedStateCheckBox(QStringLiteral("Seamless"), this);
  seamless_->setObjectName(QStringLiteral("NoiseSeamless"));
  seamless_->setAccessibleName(QStringLiteral("Repeat the noise seamlessly with the Pattern tile"));
  auto* seamless_group = new QWidget(this);
  auto* seamless_row = new QHBoxLayout(seamless_group);
  seamless_row->setContentsMargins(0, 0, 0, 0);
  seamless_row->addWidget(seamless_, 1);
  groups_[seamless_] = seamless_group;
  grid->addWidget(seamless_group, 12, 0);
  seamless_group->hide();
  bind_check_default(seamless_, defaults.seamless);
  connect(seamless_, &QCheckBox::clicked, this, [this] {
    if (refreshing_ || !begin()) return;
    {
      const QScopedValueRollback guard(committing_mode_, true);
      changed_control_ = seamless_;
      read_controls();
      refresh_visibility();
      emit_changed();
    }
    finish_number();
  });
  for (auto* field : {w_, speed_, offset_x_, offset_y_, scale_, octaves_, roughness_, contrast_, seed_, minkowski_, smoothness_,
                      gabor_bandwidth_, gabor_frequency_, gabor_anisotropy_, gabor_angle_,
                      phasor_normalization_,phasor_phase_,box_softness_,ripple_spacing_,ripple_damping_,ripple_phase_,
                      spot_density_,spot_radius_,spot_softness_,scale_x_,scale_y_,rotation_,
                      scratch_width_,scratch_waviness_,scratch_density_,stone_distortion_,wave_frequency_,wave_frequency_variation_,wave_angle_,wave_angle_variation_,wave_phase_}) {
    if(!field)continue;
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [this,field](double) { if(!refreshing_)changed_control_=field;preview_number(); });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish_field_edit(); });
    field->setEditingCanceledCallback([this] { cancel_number(); });
  }
  setSettings(settings_);
}

void NoiseSettingsControl::configureLeadingWidgets(const LeadingFactory& factory,std::function<void()> refresh) {
  if(animation_refresh_) return;
  const std::pair<std::string_view,QWidget*> fields[]{
    {"family",family_},{"frequency",scale_},{"use_w",use_w_},{"w",w_},{"speed",speed_},
    {"offset_x",offset_x_},{"offset_y",offset_y_},{"scale_x",scale_x_},{"scale_y",scale_y_},{"rotation",rotation_},
    {"octaves",octaves_},{"roughness",roughness_},{"contrast",contrast_},{"seed",seed_},
    {"cellular_output",output_},{"cellular_metric",metric_},{"minkowski_exponent",minkowski_},
    {"cellular_smoothness",smoothness_},{"gabor_bandwidth",gabor_bandwidth_},
    {"gabor_frequency",gabor_frequency_},{"gabor_anisotropy",gabor_anisotropy_},{"gabor_angle",gabor_angle_},
    {"phasor_normalization",phasor_normalization_},{"phasor_phase",phasor_phase_},{"box_softness",box_softness_},
    {"ripple_spacing",ripple_spacing_},{"ripple_damping",ripple_damping_},{"ripple_phase",ripple_phase_},
    {"spot_density",spot_density_},{"spot_radius",spot_radius_},{"spot_softness",spot_softness_},
    {"scratch_width",scratch_width_},{"scratch_waviness",scratch_waviness_},{"scratch_density",scratch_density_},{"stone_distortion",stone_distortion_},{"wave_frequency",wave_frequency_},{"wave_frequency_variation",wave_frequency_variation_},{"wave_angle",wave_angle_},{"wave_angle_variation",wave_angle_variation_},{"wave_phase",wave_phase_},
    {"mapping",mapping_},
    {"seamless",seamless_}};
  for(const auto& [name,field]:fields) {
    if(!field)continue;
    auto* group=groups_.value(field);
    auto* row=static_cast<QHBoxLayout*>(group->layout()); row->setSpacing(5);
    if(auto* leading=factory(name,field,group)) row->insertWidget(0,leading,0,Qt::AlignVCenter);
  }
  scale_->setToolTip(QStringLiteral("Scale is reciprocal frequency; animation curves use canonical frequency units"));
  animation_refresh_=std::move(refresh); animation_refresh_();
}

void NoiseSettingsControl::useNodeLayout() {
  auto* grid = static_cast<QGridLayout*>(layout());
  struct Item { QWidget* widget; int row, column; };
  std::vector<Item> items;
  for (int i = 0; i < grid->count(); ++i) {
    int row, column, rows, columns; grid->getItemPosition(i, &row, &column, &rows, &columns);
    items.push_back({grid->itemAt(i)->widget(), row, column});
  }
  for (const auto& item : items) grid->removeWidget(item.widget);
  std::array<QWidget*, 3> contents{};
  std::array<QGridLayout*, 3> layouts{};
  const QString titles[]{"Signal", "Mapping", "Evolution"};
  for (std::size_t i = 0; i < contents.size(); ++i) {
    contents[i] = new QWidget(this); layouts[i] = new QGridLayout(contents[i]);
    layouts[i]->setContentsMargins(0, 0, 0, 0); layouts[i]->setVerticalSpacing(6);
    auto* section = new CollapsibleAttributeSection(titles[i], contents[i], this);
    section->setExpanded(i == 0); grid->addWidget(section, static_cast<int>(i), 0);
  }
  for (const auto& item : items) {
    const bool mapping = (item.row >= 2 && item.row <= 4) || (item.row == 9 && item.column == 1);
    const auto group = mapping ? 1 : item.row >= 9 ? 2 : 0;
    layouts[group]->addWidget(item.widget, 2 * item.row + item.column, 0);
  }
  grid->setColumnStretch(1, 0); grid->setColumnMinimumWidth(1, 0);
}

void NoiseSettingsControl::requireW() { use_w_->hide(); }

void NoiseSettingsControl::setSeamlessAvailable(bool available) {
  if (!seamless_ || seamless_available_ == available) return;
  seamless_available_ = available;
  refresh_visibility();
}

void NoiseSettingsControl::useLogicalDomain() { if(mapping_)groups_.value(mapping_)->hide(); }

ui::ScrubbableDoubleSpinBox* NoiseSettingsControl::wEditor() const { return w_; }

ui::ScrubbableDoubleSpinBox* NoiseSettingsControl::speedEditor() const { return speed_; }

void NoiseSettingsControl::setWLeadingWidget(QWidget* widget) { static_cast<QHBoxLayout*>(w_->parentWidget()->layout())->insertWidget(0,widget); }

void NoiseSettingsControl::setSettings(const core::ScalarNoiseSettings& settings) {
  refreshing_ = true; settings_ = settings;
  const int family_index=family_->findData(static_cast<int>(settings.family));
  family_->setPlaceholderText(family_index<0?QStringLiteral("Unsupported family"):QStringLiteral("—"));
  family_->setCurrentIndex(family_index);
  scale_->setValue(1.0 / std::max(settings.frequency, 0.01));
  offset_x_->setValue(settings.offset_x); offset_y_->setValue(settings.offset_y);
  scale_x_->setValue(settings.scale_x); scale_y_->setValue(settings.scale_y);
  rotation_->setValue(settings.rotation);
  octaves_->setValue(settings.octaves);
  roughness_->setValue(settings.roughness);
  contrast_->setValue(settings.contrast);
  seed_->setValue(settings.seed);
  w_->setValue(settings.w);use_w_->setChecked(settings.use_w);
  speed_->setValue(settings.speed);
  output_->setCurrentIndex(output_->findData(static_cast<int>(settings.cellular_output)));
  metric_->setCurrentIndex(metric_->findData(static_cast<int>(settings.cellular_metric)));
  minkowski_->setValue(settings.minkowski_exponent);
  smoothness_->setValue(settings.cellular_smoothness);
  gabor_bandwidth_->setValue(settings.gabor_bandwidth);
  gabor_frequency_->setValue(settings.gabor_frequency);
  gabor_anisotropy_->setValue(settings.gabor_anisotropy);
  gabor_angle_->setValue(settings.gabor_angle);
  phasor_normalization_->setValue(settings.phasor_normalization);phasor_phase_->setValue(settings.phasor_phase);
  box_softness_->setValue(settings.box_softness);ripple_spacing_->setValue(settings.ripple_spacing);
  ripple_damping_->setValue(settings.ripple_damping);ripple_phase_->setValue(settings.ripple_phase);
  spot_density_->setValue(settings.spot_density);
  spot_radius_->setValue(settings.spot_radius);spot_softness_->setValue(settings.spot_softness);
  scratch_width_->setValue(settings.scratch_width);
  scratch_waviness_->setValue(settings.scratch_waviness);
  scratch_density_->setValue(settings.scratch_density);
  stone_distortion_->setValue(settings.stone_distortion);
  wave_frequency_->setValue(settings.wave_frequency);
  wave_frequency_variation_->setValue(settings.wave_frequency_variation);
  wave_angle_->setValue(settings.wave_angle);
  wave_angle_variation_->setValue(settings.wave_angle_variation);
  wave_phase_->setValue(settings.wave_phase);
  if(mapping_)mapping_->setCurrentIndex(mapping_->findData(int(settings.mapping)));
  if (seamless_) seamless_->setChecked(settings.seamless);
  refresh_visibility(); refreshing_ = false;
  if(animation_refresh_) animation_refresh_();
}

const core::ScalarNoiseSettings& NoiseSettingsControl::settings() const noexcept {
return settings_;
}

bool NoiseSettingsControl::editingW() const noexcept {return changed_control_==w_;}

bool NoiseSettingsControl::editingSpeed() const noexcept {return changed_control_==speed_;}

core::ScalarNoiseProperties NoiseSettingsControl::changedProperties() const {
core::ScalarNoiseProperties patch;
applyChangedSetting(patch);
return patch;
}

void NoiseSettingsControl::setMixedSettings(const std::vector<core::ScalarNoiseSettings>& values) {
  if(values.empty())return;setSettings(values.front());refreshing_=true;
  const auto mixed=[&](auto get){return std::ranges::any_of(values,[&](const auto& v){return get(v)!=get(values.front());});};
  const auto number=[&](auto* field,auto get){set_numeric_mixed(*field,mixed(get),get(values.front()));};
  number(w_,[](auto& n){return n.w;});number(scale_,[](auto& n){return 1/n.frequency;});
  number(speed_,[](auto& n){return n.speed;});
  number(offset_x_,[](auto& n){return n.offset_x;});number(offset_y_,[](auto& n){return n.offset_y;});
  number(scale_x_,[](auto& n){return n.scale_x;});number(scale_y_,[](auto& n){return n.scale_y;});
  number(rotation_,[](auto& n){return n.rotation;});
  number(octaves_,[](auto& n){return double(n.octaves);});number(roughness_,[](auto& n){return n.roughness;});
  number(seed_,[](auto& n){return double(n.seed);});number(minkowski_,[](auto& n){return n.minkowski_exponent;});
  number(smoothness_,[](auto& n){return n.cellular_smoothness;});number(gabor_bandwidth_,[](auto& n){return n.gabor_bandwidth;});
  number(gabor_frequency_,[](auto& n){return n.gabor_frequency;});number(gabor_anisotropy_,[](auto& n){return n.gabor_anisotropy;});number(gabor_angle_,[](auto& n){return n.gabor_angle;});
  if(mixed([](auto& n){return n.family;})){family_->setPlaceholderText("—");family_->setCurrentIndex(-1);}
  if(mixed([](auto& n){return n.cellular_output;}))output_->setCurrentIndex(-1);
  if(mixed([](auto& n){return n.cellular_metric;}))metric_->setCurrentIndex(-1);
  if(mixed([](auto& n){return n.use_w;}))use_w_->setCheckState(Qt::PartiallyChecked);
  number(contrast_, [](auto& n) { return n.contrast; });
  number(phasor_normalization_,[](auto& n){return n.phasor_normalization;});number(phasor_phase_,[](auto& n){return n.phasor_phase;});
  number(box_softness_,[](auto& n){return n.box_softness;});number(ripple_spacing_,[](auto& n){return n.ripple_spacing;});
  number(ripple_damping_,[](auto& n){return n.ripple_damping;});number(ripple_phase_,[](auto& n){return n.ripple_phase;});
  number(spot_density_,[](auto& n){return n.spot_density;});
  number(spot_radius_,[](auto& n){return n.spot_radius;});number(spot_softness_,[](auto& n){return n.spot_softness;});
  number(scratch_width_,[](auto& n){return n.scratch_width;});
  number(scratch_waviness_,[](auto& n){return n.scratch_waviness;});
  number(scratch_density_,[](auto& n){return n.scratch_density;});
  number(stone_distortion_,[](auto& n){return n.stone_distortion;});
  number(wave_frequency_,[](auto& n){return n.wave_frequency;});
  number(wave_frequency_variation_,[](auto& n){return n.wave_frequency_variation;});
  number(wave_angle_,[](auto& n){return n.wave_angle;});
  number(wave_angle_variation_,[](auto& n){return n.wave_angle_variation;});
  number(wave_phase_,[](auto& n){return n.wave_phase;});
  if(mapping_&&mixed([](auto& n){return n.mapping;}))mapping_->setCurrentIndex(-1);
  if (seamless_ && mixed([](auto& n) { return n.seamless; })) {
    seamless_->setCheckState(Qt::PartiallyChecked);
  }
  refresh_visibility();refreshing_=false;
}

vecto::ui::ScrubbableDoubleSpinBox* NoiseSettingsControl::number(
    QGridLayout* grid, int row, int column, QString label,
    QString object_name, double low, double high, int decimals,
    double initial) {
  auto* group = new QWidget(this);
  group->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto* layout = new QHBoxLayout(group);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(0);
  auto* field = new vecto::ui::ScrubbableDoubleSpinBox(group);
  field->setObjectName(object_name); field->setAccessibleName(label);
  field->setFieldLabel(label);
  field->setRange(low, high); field->setDecimals(decimals);
  field->setSingleStep(decimals == 0 ? 1.0 : 0.01);
  field->setScrubStep(decimals == 0 ? 1.0 : 0.01);
  field->setScrubModifierSteps(decimals == 0 ? 1.0 : 0.001, decimals == 0 ? 10.0 : 0.1);
  field->setValue(initial); field->setDefaultValue(initial);
  field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  layout->addWidget(field); grid->addWidget(group, row, column);
  groups_[field] = group; return field;
}

QWidget* NoiseSettingsControl::combo(QGridLayout* grid, int row, int column, QString label,
               QString object_name, QComboBox*& field) {
  auto* group = new QWidget(this);
  group->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto* layout = new QHBoxLayout(group);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
  layout->addWidget(new QLabel(label, group));
  field = new QComboBox(group); field->setObjectName(object_name);
  field->setAccessibleName(label);
  field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  layout->addWidget(field, 1); grid->addWidget(group, row, column);
  groups_[field]=group; return group;
}

void NoiseSettingsControl::read_controls() {
  if(family_->currentIndex()>=0)settings_.family = static_cast<core::ScalarNoiseFamily>(family_->currentData().toInt());
  settings_.frequency = 1.0 / std::max(scale_->value(), 1.0 / core::kScalarNoiseMaxFrequency);
  settings_.offset_x = offset_x_->value(); settings_.offset_y = offset_y_->value();
  settings_.scale_x = scale_x_->value(); settings_.scale_y = scale_y_->value();
  settings_.rotation = rotation_->value();
  settings_.octaves = static_cast<std::uint32_t>(octaves_->value());
  settings_.roughness = roughness_->value();
  settings_.contrast = contrast_->value();
  settings_.w=w_->value();settings_.use_w=use_w_->isChecked();
  settings_.speed=speed_->value();
  settings_.seed = static_cast<std::int32_t>(seed_->value());
  settings_.cellular_output = static_cast<core::ScalarNoiseCellularOutput>(
      output_->currentData().toInt());
  settings_.cellular_metric = static_cast<core::ScalarNoiseCellularMetric>(
      metric_->currentData().toInt());
  if (settings_.cellular_output == core::ScalarNoiseCellularOutput::distance_to_edge)
    settings_.cellular_metric = core::ScalarNoiseCellularMetric::euclidean;
  settings_.minkowski_exponent = minkowski_->value();
  settings_.cellular_smoothness = smoothness_->value();
  settings_.gabor_bandwidth = gabor_bandwidth_->value();
  settings_.gabor_frequency = gabor_frequency_->value();
  settings_.gabor_anisotropy = gabor_anisotropy_->value();
  settings_.gabor_angle = gabor_angle_->value();
  settings_.phasor_normalization=phasor_normalization_->value();settings_.phasor_phase=phasor_phase_->value();
  settings_.box_softness=box_softness_->value();settings_.ripple_spacing=ripple_spacing_->value();
  settings_.ripple_damping=ripple_damping_->value();settings_.ripple_phase=ripple_phase_->value();
  settings_.spot_density=spot_density_->value();
  settings_.spot_radius=spot_radius_->value();settings_.spot_softness=spot_softness_->value();
  settings_.scratch_width=scratch_width_->value();
  settings_.scratch_waviness=scratch_waviness_->value();
  settings_.scratch_density=scratch_density_->value();
  settings_.stone_distortion=stone_distortion_->value();
  settings_.wave_frequency=wave_frequency_->value();
  settings_.wave_frequency_variation=wave_frequency_variation_->value();
  settings_.wave_angle=wave_angle_->value();
  settings_.wave_angle_variation=wave_angle_variation_->value();
  settings_.wave_phase=wave_phase_->value();
  if(mapping_)settings_.mapping=static_cast<core::ScalarNoiseMapping>(mapping_->currentData().toInt());
  if (seamless_) settings_.seamless = seamless_->isChecked();
}

void NoiseSettingsControl::refresh_visibility() {
  const bool mixed=family_->currentIndex()<0;
  const bool cellular = mixed || settings_.family == core::ScalarNoiseFamily::cellular;
  const bool gabor = !mixed&&(settings_.family == core::ScalarNoiseFamily::gabor||settings_.family==core::ScalarNoiseFamily::phasor);
  const bool single=settings_.family==core::ScalarNoiseFamily::white||settings_.family==core::ScalarNoiseFamily::box||settings_.family==core::ScalarNoiseFamily::sparse||settings_.family==core::ScalarNoiseFamily::ripple;
  const bool metric = output_->currentIndex()<0 || settings_.cellular_output!=core::ScalarNoiseCellularOutput::distance_to_edge;
  groups_[octaves_]->setVisible(mixed || (!cellular&&!single));
  groups_[roughness_]->setVisible(mixed || (!cellular&&!single));
  groups_[w_]->setVisible(use_w_->checkState()!=Qt::Unchecked);
  if (seamless_) {
    // A Seamless noise follows the Pattern tile, so Mapping has no effect.
    groups_[seamless_]->setVisible(seamless_available_);
    const bool tiled = seamless_available_ && seamless_->checkState() != Qt::Unchecked;
    if (mapping_) groups_[mapping_]->setEnabled(!tiled);
    // The tile repeats along its own axes, so a Seamless noise does not turn.
    groups_[rotation_]->setEnabled(!tiled);
  }
  groups_[speed_]->setVisible(use_w_->checkState()!=Qt::Unchecked);
  output_group_->setVisible(cellular); metric_group_->setVisible(cellular && metric);
  groups_[minkowski_]->setVisible(cellular && metric &&
      (metric_->currentIndex()<0 || settings_.cellular_metric == core::ScalarNoiseCellularMetric::minkowski));
  groups_[smoothness_]->setVisible(cellular &&
      (output_->currentIndex()<0 || settings_.cellular_output == core::ScalarNoiseCellularOutput::smooth_f1));
  metric_->setEnabled(settings_.cellular_output !=
      core::ScalarNoiseCellularOutput::distance_to_edge);
  groups_[gabor_bandwidth_]->setVisible(gabor);
  groups_[gabor_frequency_]->setVisible(gabor);
  groups_[gabor_anisotropy_]->setVisible(gabor);
  groups_[gabor_angle_]->setVisible(gabor);
  const bool phasor=!mixed&&settings_.family==core::ScalarNoiseFamily::phasor;
  groups_[phasor_normalization_]->setVisible(phasor);groups_[phasor_phase_]->setVisible(phasor);
  groups_[box_softness_]->setVisible(!mixed&&settings_.family==core::ScalarNoiseFamily::box);
  const bool ripple=!mixed&&settings_.family==core::ScalarNoiseFamily::ripple;
  groups_[ripple_spacing_]->setVisible(ripple);groups_[ripple_damping_]->setVisible(ripple);groups_[ripple_phase_]->setVisible(ripple);
  const bool spots=!mixed&&settings_.family==core::ScalarNoiseFamily::sparse;
  groups_[spot_density_]->setVisible(spots);groups_[spot_radius_]->setVisible(spots);groups_[spot_softness_]->setVisible(spots);
  const bool scratches=!mixed&&settings_.family==core::ScalarNoiseFamily::scratches;
  for(auto* field:{scratch_width_,scratch_waviness_,scratch_density_})groups_[field]->setVisible(scratches);
  groups_[stone_distortion_]->setVisible(!mixed&&settings_.family==core::ScalarNoiseFamily::stone);
  const bool wave=!mixed&&settings_.family==core::ScalarNoiseFamily::wave;
  for(auto* field:{wave_frequency_,wave_frequency_variation_,wave_angle_,wave_angle_variation_,wave_phase_})groups_[field]->setVisible(wave);
}

bool NoiseSettingsControl::begin() {
  if (gesture_active_) return true;
  if (callbacks_.begin_gesture && !callbacks_.begin_gesture()) return false;
  gesture_active_ = true; return true;
}

void NoiseSettingsControl::emit_changed() {
  if (callbacks_.changed) callbacks_.changed(settings_);
  if(animation_refresh_) animation_refresh_();
}

void NoiseSettingsControl::commit_combo() {
  if (refreshing_ || !begin()) return;
  {
    const QScopedValueRollback guard(committing_mode_,true);
    changed_control_=sender();
    read_controls();
    const QSignalBlocker blocker(metric_);
    metric_->setCurrentIndex(metric_->findData(static_cast<int>(settings_.cellular_metric)));
    refresh_visibility(); emit_changed();
  }
  finish_number();
}

void NoiseSettingsControl::preview_number() {
  if (refreshing_ || !begin()) return;
  read_controls(); refresh_visibility(); emit_changed();
}

void NoiseSettingsControl::finish_field_edit() {
  // A field-menu boundary can complete a different field from the one edited.
  // Mode-driven focus-out waits until the new mode has actually been streamed.
  if(committing_mode_)return;
  finish_number();
}

void NoiseSettingsControl::finish_number() {
  if (!gesture_active_) return;
  gesture_active_ = false;
  if (callbacks_.finish_gesture) callbacks_.finish_gesture();
}

void NoiseSettingsControl::cancel_number() {
  if (!gesture_active_) return;
  gesture_active_ = false;
  if (callbacks_.cancel_gesture) callbacks_.cancel_gesture();
}

}  // namespace vecto::ui::windows
