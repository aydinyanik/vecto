#include "slice001_controls.hpp"
#include "vecto/core/barcode_options.hpp"
#include "live_paint_controls.hpp"
#include "material_channel_list.hpp"
#include "particle_section_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "dimension_controls.hpp"
#include "barcode_controls.hpp"
#include "selection_object_controls.hpp"
#include "character_actions_controls.hpp"
#include "character_controls.hpp"
#include "game_character_controls.hpp"
#include "primitive_inspector_layout.hpp"
#include "solved_camera_field.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

ObjectTypePropertiesPanel::ObjectTypePropertiesPanel(core::EditorServices& editor, std::function<void()> changed,
                         std::function<void()> preview,
                         std::function<void(QString)> failed,
                         std::function<void(core::Uuid)> pick_blend_spine,
                         std::function<void()> add_rig_chain,
                         const std::vector<core::PropertyDescriptor>& schema,
                         QWidget* parent)
  : QScrollArea(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)),
      pick_blend_spine_(std::move(pick_blend_spine)), add_rig_chain_(std::move(add_rig_chain)) {
  for (const auto& property : schema) property_ids_.push_back(property.id);
  setObjectName(QStringLiteral("objectTypePropertiesPanel"));
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  auto* body = new QWidget;
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(4, 4, 4, 4);
  status_ = new QLabel(body);
  status_->setObjectName(QStringLiteral("objectPropertiesSummary"));
  status_->setWordWrap(true);
  layout->addWidget(status_);
  auto* properties = new QWidget;
  auto* properties_layout = new QVBoxLayout(properties);
  properties_layout->setContentsMargins(2, 2, 2, 2);
  // 3D Particle System: the Simulation group (Render, Emission and Particle are own tabs).
  if(supports(core::kParticle3DSpace)) {
    const auto group=add_attribute_group(properties_layout,QStringLiteral("Simulation"),properties);
    auto* row=new QWidget(properties);auto* line=new QHBoxLayout(row);line->setContentsMargins(0,0,0,0);
    auto* label=new QLabel(QStringLiteral("Simulation Space"),row);line->addWidget(label);
    particle_space_=new QComboBox(row);particle_space_->setObjectName(QStringLiteral("Object_particles3d.space"));
    particle_space_->setAccessibleName(QStringLiteral("Simulation Space"));
    particle_space_->addItems({QStringLiteral("World"),QStringLiteral("Local")});
    particle_space_->setPlaceholderText(QStringLiteral("—"));initialize_property(particle_space_,0);
    label->setBuddy(particle_space_);
    particle_space_key_=authored_property_key(editor_,std::string(core::kParticle3DSpace),changed_,failed_,
        particle_space_,particle_space_,true);
    line->addWidget(particle_space_,1);group.column->addWidget(row);
    connect(particle_space_,&QComboBox::currentIndexChanged,this,[this](int index) {
      if(refreshing_ || index<0)return;
      const auto result=editor_.properties.set_properties({{std::string(core::kParticle3DSpace),double(index)}},"Set Simulation Space");
      if(!result.ok)failed_(QString::fromStdString(result.message));else changed_();
    });
    for(const auto* id:{"particles3d.maximum","particles3d.tick_rate","particles3d.substeps","particles3d.pre_roll"}) {
      const auto& spec=*std::ranges::find(core::kParticle3DNumbers,std::string_view(id),&core::Particle3DNumber::id);
      add_number(group.column,QString::fromUtf8(spec.label.data(),qsizetype(spec.label.size())),spec.id,
          core::Particle3DIntent{}.*spec.member,spec.minimum,spec.integral);
    }
    const auto row_of=[&](const char* id)->QWidget* {
      auto* widget=properties->findChild<QWidget*>(QStringLiteral("Object_")+QString::fromLatin1(id));
      while(widget && widget->parentWidget()!=group.column->parentWidget())widget=widget->parentWidget();
      return widget;
    };
    if(auto* rate=row_of("particles3d.tick_rate"),*steps=row_of("particles3d.substeps");rate && steps)
      pair_property_rows(group.column,rate,steps);
  }
  add_number(properties_layout, QStringLiteral("Hotspot X"), "recording.hotspot_x", 0.0, -100000.0);
  add_number(properties_layout, QStringLiteral("Hotspot Y"), "recording.hotspot_y", 0.0, -100000.0);
  add_number(properties_layout, QStringLiteral("Click Duration (s)"), "recording.click_duration", 0.35, 0.01);
  if (supports("recording.cleanup.enabled")) setup_recording_controls(properties_layout);
  // 3D particle Emitter: Shape, Birth and Velocity groups (Particle is its own tab).
  if(supports(core::kParticle3DEmitterShape)) {
    auto* controls=new ParticleSectionControls(editor_,ParticleSectionControls::Section::emitter,changed_,preview_,failed_,properties);
    properties_layout->addWidget(controls);particle_sections_.push_back(controls);
  }
  // 3D particle Collide operator: Collider and Response groups.
  if(supports(core::kParticle3DColliderShape)) {
    auto* controls=new ParticleSectionControls(editor_,ParticleSectionControls::Section::collide,changed_,preview_,failed_,properties);
    properties_layout->addWidget(controls);particle_sections_.push_back(controls);
  }
  // 3D particle Speed, Kill, Spin, Align, Follow Path, Repel, Flock, Change Group, Grid Flow, Avoid, Follow Surface and Form operators
  // (Mode or Axis and its values), Conditions, the Sprite's frame timing, the Trail's shaping and Connect lines.
  for(const auto& [id,section]:{std::pair{core::kParticle3DSpeedMode,ParticleSectionControls::Section::speed},
      std::pair{core::kParticle3DKillMode,ParticleSectionControls::Section::kill},
      std::pair{core::kParticle3DSpinAxis,ParticleSectionControls::Section::spin},
      std::pair{core::kParticle3DAlignAxis,ParticleSectionControls::Section::align},
      std::pair{core::kParticle3DFollowEnd,ParticleSectionControls::Section::follow},
      std::pair{core::kParticle3DSpriteTiming,ParticleSectionControls::Section::sprite},
      std::pair{core::kParticle3DTrailBlend,ParticleSectionControls::Section::trail},
      std::pair{std::string_view{"particles3d.repel_strength"},ParticleSectionControls::Section::repel},
      std::pair{std::string_view{"particles3d.flock_cohesion"},ParticleSectionControls::Section::flock},
      std::pair{core::kParticle3DConditionProperty,ParticleSectionControls::Section::condition},
      std::pair{core::kParticle3DChangeTarget,ParticleSectionControls::Section::change_group},
      std::pair{core::kParticle3DGridChange,ParticleSectionControls::Section::grid_flow},
      std::pair{core::kParticle3DAvoidResponse,ParticleSectionControls::Section::avoid},
      std::pair{core::kParticle3DSurfaceMovement,ParticleSectionControls::Section::surface_follow},
      std::pair{core::kParticle3DFormApproach,ParticleSectionControls::Section::form},
      std::pair{core::kParticle3DConnectBlend,ParticleSectionControls::Section::connect},
      std::pair{core::kParticle3DKaleidoscopeRadial,ParticleSectionControls::Section::kaleidoscope}})
    if(supports(id)) {
      auto* controls=new ParticleSectionControls(editor_,section,changed_,preview_,failed_,properties);
      properties_layout->addWidget(controls);particle_sections_.push_back(controls);
    }
  setup_perspective_controls(properties, properties_layout);
  setup_pattern_controls(properties, properties_layout);
  setup_live_paint_controls(properties, properties_layout);
  // The Material's channel list (procedural-materials.md 8). Panels are kept per primary kind.
  if (const auto& primary = editor_.session.inspected_selection().primary;
      primary && core::is_material(editor_.session.document(), *primary)) {
    material_channels_ = new MaterialChannelList(editor_, changed_, failed_, properties);
    properties_layout->addWidget(material_channels_);
  }
  // A Material's Displacement (shader-graph.md SG-007, 4.7): sizes the displacement its Height
  // channel gives meshes and the 3D Preview through the generated Surface Output.
  if (supports(core::kPrimitiveMaterialDisplacementScale)) {
    const auto group = add_attribute_group(properties_layout, QStringLiteral("Displacement"), properties);
    add_number(group.column, QStringLiteral("Displacement Scale"), core::kPrimitiveMaterialDisplacementScale,
               core::kMaterialDefaultDisplacementScale, 0.0);
    add_number(group.column, QStringLiteral("Midlevel"), core::kPrimitiveMaterialDisplacementMidlevel,
               core::kMaterialDefaultDisplacementMidlevel, 0.0);
  }
  if (supports("selection.include")) {
    selections_ = new SelectionObjectControls(editor_, changed_, preview_, failed_, properties);
    properties_layout->addWidget(selections_);
  }
  if (supports("dimension.offset")) {
    dimensions_ = new DimensionControls(editor_, changed_, failed_, [this](auto ids, bool start) {
      if (pick_dimension) pick_dimension(std::move(ids), start);
    }, [this](QBoxLayout* row, const core::DimensionNumber& spec) {
      add_number(row, QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())), spec.id, spec.initial, spec.minimum, spec.integral);
    }, properties);
    properties_layout->addWidget(dimensions_);
  }
  if (supports(core::kBoneLength)) setup_bone_controls(properties, properties_layout);
  // The Character Definition of the selected character or the character a part belongs to.
  character_ = new CharacterControls(editor_, changed_, failed_, properties);
  properties_layout->addWidget(character_);
  // The Actions of the selected Group or Bone (GAME-003), on a defined character's root only (GAME-046).
  actions_ = new CharacterActionsControls(editor_, changed_, failed_, properties);
  properties_layout->addWidget(actions_);
  // GAME-004, GAME-045: the Game Export settings of a Bone that is a defined character.
  if (supports(core::kBoneLength)) {
    game_character_ = new GameCharacterControls(editor_, changed_, failed_, properties);
    properties_layout->addWidget(game_character_);
  }
  if (supports(core::kBlendSpacingMode))
    setup_blend_controls(properties, properties_layout);
  if (supports("filter_layer.application")) {
    auto* row = new QWidget(properties);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(QStringLiteral("Application"), row);
    line->addWidget(label);
    filter_application_ = new QComboBox(row);
    filter_application_->setObjectName(QStringLiteral("FilterLayerApplication"));
    filter_application_->setAccessibleName(QStringLiteral("FX layer Application"));
    filter_application_->addItem(QStringLiteral("Combined"), QStringLiteral("combined"));
    filter_application_->addItem(QStringLiteral("Per Object"), QStringLiteral("per-object"));
    filter_application_->setPlaceholderText(QStringLiteral("—"));
    initialize_property(filter_application_, 0);
    label->setBuddy(filter_application_);
    filter_application_key_ = authored_property_key(editor_, "filter_layer.application",
        changed_, failed_, filter_application_, filter_application_);
    line->addWidget(filter_application_, 1);
    properties_layout->addWidget(row);
    connect(filter_application_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (refreshing_ || index < 0) return;
      const auto result = editor_.properties.set_properties({{"filter_layer.application",
          filter_application_->currentData().toString().toStdString()}},
          "Set FX layer Application");
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    });
    add_number(properties_layout, QStringLiteral("Reach"), "filter_layer.reach", -1.0, -1.0, true);
  }
  if (supports(core::kPrimitiveTetrominoShape)) {
    auto* row = new QWidget(properties);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(QStringLiteral("Shape"), row);
    line->addWidget(label);
    tetromino_shape_ = new QComboBox(row);
    tetromino_shape_->setObjectName(QStringLiteral("Object_primitive.tetromino.shape"));
    tetromino_shape_->setAccessibleName(QStringLiteral("Tetromino Shape"));
    tetromino_shape_->addItems({QStringLiteral("I"), QStringLiteral("O"),
        QStringLiteral("T"), QStringLiteral("S"), QStringLiteral("Z"),
        QStringLiteral("J"), QStringLiteral("L")});
    tetromino_shape_->setPlaceholderText(QStringLiteral("—"));
    initialize_property(tetromino_shape_, static_cast<int>(core::TetrominoShape::t));
    label->setBuddy(tetromino_shape_);
    tetromino_shape_key_ = authored_property_key(editor_,
        std::string(core::kPrimitiveTetrominoShape), changed_, failed_,
        tetromino_shape_, tetromino_shape_, true);
    line->addWidget(tetromino_shape_, 1);
    properties_layout->addWidget(row);
    connect(tetromino_shape_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (refreshing_ || index < 0) return;
      const auto result = editor_.properties.set_properties(
          {{std::string(core::kPrimitiveTetrominoShape), static_cast<double>(index)}},
          "Set Tetromino Shape");
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    });
  }
  if (supports(core::kPrimitiveFractalAlgorithm)) {
    auto* row = new QWidget(properties);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(QStringLiteral("Algorithm"), row);
    line->addWidget(label);
    fractal_algorithm_ = new QComboBox(row);
    fractal_algorithm_->setObjectName(QStringLiteral("Object_primitive.fractal.algorithm"));
    fractal_algorithm_->setAccessibleName(QStringLiteral("Fractal Curve Algorithm"));
    for (const auto& definition : core::kFractalCurveDefinitions) {
      fractal_algorithm_->addItem(QString::fromUtf8(definition.name.data(), definition.name.size()));
      fractal_algorithm_->setItemData(fractal_algorithm_->count() - 1,
          QStringLiteral("Complete curve detail is capped at order %1; higher authored orders retain this detail.")
              .arg(definition.max_order), Qt::ToolTipRole);
    }
    fractal_algorithm_->setPlaceholderText(QStringLiteral("—"));
    initialize_property(fractal_algorithm_, static_cast<int>(core::FractalCurveAlgorithm::hilbert));
    label->setBuddy(fractal_algorithm_);
    fractal_algorithm_key_ = authored_property_key(editor_,
        std::string(core::kPrimitiveFractalAlgorithm), changed_, failed_,
        fractal_algorithm_, fractal_algorithm_, true);
    line->addWidget(fractal_algorithm_, 1);
    properties_layout->addWidget(row);
    connect(fractal_algorithm_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (refreshing_ || index < 0) return;
      const auto result = editor_.properties.set_properties(
          {{std::string(core::kPrimitiveFractalAlgorithm), static_cast<double>(index)}},
          "Set Fractal Curve Algorithm");
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    });
  }
  add_number(properties_layout, QStringLiteral("Size"), core::kPrimitiveSize, 80.0, 0.0);
  add_number(properties_layout, QStringLiteral("Width"), core::kPrimitiveWidth, 200.0, 0.0);
  add_number(properties_layout, QStringLiteral("Height"), core::kPrimitiveHeight, 200.0, 0.0);
  setup_pattern_grid_controls(properties, properties_layout);
  setup_qr_code_controls(properties, properties_layout);
  if (supports("primitive.barcode.symbology")) {
    barcode_ = new BarcodeControls(editor_, changed_, failed_,
        [this](QBoxLayout* destination, const core::BarcodeProperty& spec) {
          add_number(destination, QString::fromUtf8(spec.label.data(), spec.label.size()), spec.id,
              std::get<double>(spec.read(core::BarcodeIntent{})), spec.minimum, spec.discrete);
          auto* control = fields_.back().control;
          control->editor()->setRange(spec.minimum, spec.maximum);
          control->editor()->setSingleStep(spec.step);
          control->editor()->setScrubStep(spec.step);
          control->editor()->setStepFinishedCallback([this] { commit(); });
          return control;
        }, properties);
    properties_layout->addWidget(barcode_);
  }
  add_number(properties_layout, QStringLiteral("Radius"), core::kPrimitiveRadius, 100.0, 0.0);
  add_number(properties_layout, QStringLiteral("Numerator (p)"),
             core::kPrimitiveRoseNumerator, 5.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("Denominator (q)"),
             core::kPrimitiveRoseDenominator, 1.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("n"),
             core::kPrimitiveMaurerRoseN, 7.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("Step (d°)"),
             core::kPrimitiveMaurerRoseD, 29.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("X Frequency"),
             core::kPrimitiveLissajousFrequencyX, 3.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("Y Frequency"),
             core::kPrimitiveLissajousFrequencyY, 2.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("Phase"),
             core::kPrimitiveLissajousPhase, 90.0, -36000.0);
  add_number(properties_layout, QStringLiteral("Cusps"), core::kPrimitiveHypocycloidCusps, 7.0, 3.0, true);
  add_number(properties_layout, QStringLiteral("Levels"), core::kPrimitiveHypocycloidLevels, 5.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("Phase"), core::kPrimitiveHypocycloidPhase, 0.0, -36000.0);
  add_number(properties_layout, QStringLiteral("Order"), core::kPrimitiveFractalOrder, 3.0, 1.0, true);
  add_number(properties_layout, QStringLiteral("Inner Radius"),
             core::kPrimitiveInnerRadius, 50.0, 0.0);
  add_number(properties_layout, QStringLiteral("Start Angle"),
             core::kPrimitiveStartAngle, 0.0, -36000.0);
  add_number(properties_layout, QStringLiteral("Sweep Angle"),
             core::kPrimitiveSweepAngle, 360.0, -36000.0);
  add_number(properties_layout, QStringLiteral("Points"),
             core::kPrimitivePointCount, 5.0, 3.0, true);
  add_number(properties_layout, QStringLiteral("Corner Radius"),
             core::kPrimitiveCornerRadius, 0.0, 0.0);
  add_number(properties_layout, QStringLiteral("Inner Corner Radius"),
             core::kPrimitiveInnerCornerRadius, 0.0, 0.0);
  add_number(properties_layout, QStringLiteral("Thickness"),
             core::kPrimitiveThickness, 40.0, 0.0);
  add_number(properties_layout, QStringLiteral("Head Length"),
             core::kPrimitiveHeadLength, 70.0, 0.0);
  if (supports(core::kPrimitiveDoubleSided)) {
  double_sided_ = new MixedStateCheckBox(QStringLiteral("Double Sided"), properties);
  double_sided_->setObjectName(QStringLiteral("Object_primitive.double_sided"));
  double_sided_->setAccessibleName(QStringLiteral("Arrow double sided"));
  double_sided_->setTristate(true);
  bind_check_default(double_sided_, core::PrimitiveIntent{}.double_sided);
  double_sided_key_ = authored_property_key(editor_, std::string(core::kPrimitiveDoubleSided),
      changed_, failed_, double_sided_, double_sided_);
  properties_layout->addWidget(double_sided_);
  connect(double_sided_, &QCheckBox::checkStateChanged, this,
          [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    const auto result = editor_.properties.set_properties(
        {{std::string(core::kPrimitiveDoubleSided), state == Qt::Checked}},
        "Set Arrow Double Sided");
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else changed_();
  });
  }
  add_number(properties_layout, QStringLiteral("Hole Radius"),
             core::kPrimitiveHoleRadius, 30.0, 0.0);
  add_number(properties_layout, QStringLiteral("Top Width"),
             core::kPrimitiveTopWidth, 140.0, 0.0);
  add_number(properties_layout, QStringLiteral("Skew / Offset"),
             core::kPrimitiveSkew, 50.0, -1000000.0);
  // Line Grid builds its Seed inside its folded Variation group.
  if (!supports(core::kPrimitiveGridSpacingMode))
    add_number(properties_layout, QStringLiteral("Seed"),
               core::kPrimitiveSeed, 1.0, 0.0, true);
  if (supports(core::kPrimitiveGridSpacingMode))
    setup_grid_controls(properties, properties_layout);
  const auto row_of = [this](std::string_view id) -> QWidget* {
    if (id == core::kPrimitiveTetrominoShape) return tetromino_shape_ ? tetromino_shape_->parentWidget() : nullptr;
    if (id == core::kPrimitiveFractalAlgorithm) return fractal_algorithm_ ? fractal_algorithm_->parentWidget() : nullptr;
    if (id == core::kPrimitiveDoubleSided) return double_sided_;
    const auto found = std::ranges::find(fields_, id, &NumberField::id);
    return found == fields_.end() ? nullptr : found->control;
  };
  for (const auto& [first, second] : {std::pair<std::string_view, std::string_view>{core::kPrimitiveWidth, core::kPrimitiveHeight},
                                      {"recording.hotspot_x", "recording.hotspot_y"}})
    if (auto* a = row_of(first), *b = row_of(second); a && b) pair_property_rows(properties_layout, a, b);
  if (const auto& primary = editor_.session.inspected_selection().primary)
    if (const auto* primitive = editor_.session.document().find_primitive(*primary))
      arrange_primitive_rows(properties_layout, properties, primitive->kind, row_of);
  layout->addWidget(new CollapsibleAttributeSection(
      QStringLiteral("Object Properties"), properties, body));
  if (supports(core::kBlendSpacingMode)) {
    blend_profiles_ = new NodeProfileTabs(editor_, {
        {"blend-fill", QStringLiteral("Fill"), QStringLiteral("X: progress from each source to the next (0–1). Y: fill transition amount (0–1). Raise the curve to blend earlier; lower it to blend later.")},
        {"blend-stroke", QStringLiteral("Stroke"), QStringLiteral("X: Blend progress (0–1). Y: stroke color, width, and opacity transition (0–1).")},
        {"blend-shape", QStringLiteral("Shape"), QStringLiteral("X: Blend progress (0–1). Y: geometry and transform transition (0–1). Source endpoints remain exact.")}},
        QStringLiteral("BlendProfileTabs"), changed_, failed_, body, preview_);
    layout->addWidget(blend_profiles_);
  }
  layout->addStretch(1);
  setWidget(body);
}

void ObjectTypePropertiesPanel::refresh(const std::vector<core::PropertyDescriptor>& descriptors,
             QJsonObject* section_timings) {
  QElapsedTimer timer;
  double key_ms = 0, numeric_ms = 0;
  refreshing_ = true;
  const QSignalBlocker double_sided_block(double_sided_);
  const QSignalBlocker blend_spacing_block(blend_spacing_);
  const QSignalBlocker blend_color_space_block(blend_color_space_);
  const QSignalBlocker blend_longest_hue_route_block(blend_longest_hue_route_);
  const QSignalBlocker blend_align_block(blend_align_);
  const QSignalBlocker blend_spine_block(blend_spine_);
  const QSignalBlocker blend_enabled_block(blend_enabled_);
  const QSignalBlocker blend_reverse_spine_block(blend_reverse_spine_);
  const QSignalBlocker blend_reverse_stacking_block(blend_reverse_stacking_);
  const QSignalBlocker blend_combine_effects_block(blend_combine_effects_);
  const QSignalBlocker blend_range_map_full_block(blend_range_map_full_);
  const QSignalBlocker blend_range_wrap_block(blend_range_wrap_);
  const QSignalBlocker blend_reverse_a_block(blend_reverse_a_);
  const QSignalBlocker blend_reverse_b_block(blend_reverse_b_);
  const auto double_sided = std::ranges::find(
      descriptors, core::kPrimitiveDoubleSided, &core::PropertyDescriptor::id);
  const bool double_sided_available = double_sided != descriptors.end();
  if (double_sided_) double_sided_->setVisible(double_sided_available);
  if (double_sided_ && double_sided_available) {
    double_sided_->setCheckState(double_sided->mixed ? Qt::PartiallyChecked
        : std::get<bool>(*double_sided->common_value) ? Qt::Checked
                                                     : Qt::Unchecked);
    double_sided_key_->refresh();
  }
  std::size_t visible = double_sided_available ? 1 : 0;
  visible += refresh_recording_controls(descriptors);
  for(auto* section:particle_sections_){section->refresh();++visible;}
  if (filter_application_) {
    const auto found = std::ranges::find(descriptors, "filter_layer.application",
                                         &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end();
    filter_application_->parentWidget()->setVisible(available);
    if (available) {
      const QSignalBlocker block(filter_application_);
      filter_application_->setCurrentIndex(found->mixed ? -1 :
          std::get<std::string>(*found->common_value) == "combined" ? 0 : 1);
      ++visible;
    }
  }
  if (grid_spacing_mode_) visible += refresh_grid_controls(descriptors);
  visible += refresh_pattern_grid_controls(descriptors);
  visible += refresh_qr_code_controls(descriptors);
  if(particle_space_) {
    const auto found=std::ranges::find(descriptors,core::kParticle3DSpace,&core::PropertyDescriptor::id);
    const bool available=found!=descriptors.end();particle_space_->parentWidget()->setVisible(available);
    if(available) {
      const QSignalBlocker block(particle_space_);
      particle_space_->setCurrentIndex(found->mixed?-1:int(std::get<double>(*found->common_value)));
      ++visible;if(particle_space_key_)particle_space_key_->refresh();
    }
  }
  if (tetromino_shape_) {
    const auto found = std::ranges::find(descriptors, core::kPrimitiveTetrominoShape,
                                         &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end();
    tetromino_shape_->parentWidget()->setVisible(available);
    if (available) {
      const QSignalBlocker block(tetromino_shape_);
      tetromino_shape_->setCurrentIndex(found->mixed ? -1 :
          static_cast<int>(std::get<double>(*found->common_value)));
      ++visible;
      if (tetromino_shape_key_) tetromino_shape_key_->refresh();
    }
  }
  if (fractal_algorithm_) {
    const auto found = std::ranges::find(descriptors, core::kPrimitiveFractalAlgorithm,
                                        &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end();
    fractal_algorithm_->parentWidget()->setVisible(available);
    if (available) {
      const QSignalBlocker block(fractal_algorithm_);
      fractal_algorithm_->setCurrentIndex(found->mixed ? -1 :
          static_cast<int>(std::get<double>(*found->common_value)));
      fractal_algorithm_->setToolTip(found->mixed ? QStringLiteral("Mixed fractal algorithms") :
          fractal_algorithm_->currentData(Qt::ToolTipRole).toString());
      ++visible;
      if (fractal_algorithm_key_) fractal_algorithm_key_->refresh();
    }
  }
  if (filter_application_key_) filter_application_key_->refresh();
  visible += refresh_perspective_controls(descriptors);
  if (supports(core::kBoneLength)) visible += refresh_bone_controls(descriptors);
  if (live_paint_fills_) visible += live_paint_fills_->refresh();
  if (material_channels_) visible += material_channels_->refresh();
  if (dimensions_) visible += dimensions_->refresh();
  if (barcode_) visible += barcode_->refresh(descriptors);
  if (selections_) visible += selections_->refresh();
  if (character_) visible += character_->refresh();
  if (actions_) visible += actions_->refresh();
  if (game_character_) visible += game_character_->refresh();
  const bool blend_selected = editor_.session.inspected_selection().primary &&
      editor_.session.document().find_blend(*editor_.session.inspected_selection().primary);
  if (blend_spacing_) visible += refresh_blend_controls(descriptors, blend_selected);
  if (blend_spacing_key_) blend_spacing_key_->refresh();
  if (blend_color_space_key_) blend_color_space_key_->refresh();
  if (blend_align_key_) blend_align_key_->refresh();
  if (blend_profiles_) blend_profiles_->refresh();
  const auto refresh_toggle = [&](MixedStateCheckBox* control,
                                  std::string_view id) {
    if (!control) return;
    const auto found = std::ranges::find(
        descriptors, id, &core::PropertyDescriptor::id);
    const bool available = blend_selected && found != descriptors.end();
    control->setVisible(available);
    if (available) {
      control->setCheckState(found->mixed ? Qt::PartiallyChecked
          : std::get<bool>(*found->common_value) ? Qt::Checked
                                                : Qt::Unchecked);
      ++visible;
    }
  };
  refresh_toggle(blend_enabled_, core::kNodeEnabled);
  refresh_toggle(blend_longest_hue_route_, core::kBlendLongestHueRoute);
  if (blend_longest_hue_route_key_) blend_longest_hue_route_key_->refresh();
  if (blend_enabled_key_) blend_enabled_key_->refresh();
  refresh_toggle(blend_range_map_full_, core::kBlendRangeMapFull);
  if (blend_range_map_full_key_) blend_range_map_full_key_->refresh();
  refresh_toggle(blend_range_wrap_, core::kBlendRangeWrap);
  if (blend_range_wrap_key_) blend_range_wrap_key_->refresh();
  refresh_toggle(blend_reverse_spine_, core::kBlendReverseSpine);
  if (blend_reverse_spine_key_) blend_reverse_spine_key_->refresh();
  refresh_toggle(blend_reverse_stacking_, core::kBlendReverseStacking);
  if (blend_reverse_stacking_key_) blend_reverse_stacking_key_->refresh();
  refresh_toggle(blend_combine_effects_, core::kBlendCombineEffects);
  if (blend_combine_effects_key_) blend_combine_effects_key_->refresh();
  refresh_toggle(blend_reverse_a_, core::kBlendReverseA);
  if (blend_reverse_a_key_) blend_reverse_a_key_->refresh();
  refresh_toggle(blend_reverse_b_, core::kBlendReverseB);
  if (blend_reverse_b_key_) blend_reverse_b_key_->refresh();
  for (auto& field : fields_) {
    const auto found = std::ranges::find(descriptors, field.id,
                                         &core::PropertyDescriptor::id);
    bool available = found != descriptors.end();
    available = available && pattern_field_visible(field.id, descriptors);
    available = available && qr_field_visible(field.id);
    if (available && field.id.starts_with("primitive.barcode.")) {
      const auto& document = editor_.session.displayed_document();
      available = std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& owner) {
        const auto* primitive = document.find_primitive(owner);
        return primitive && core::primitive_property_visible(*primitive, field.id);
      });
      // Named per-symbology values replace the numeric field for that option.
      available = available && (!barcode_ || barcode_->shows_number(field.id));
    }
    available = available && perspective_field_visible(field.id);
    if (available && blend_spacing_ && blend_selected && field.id == core::kBlendIntermediateCount)
      available = blend_spacing_->currentData().toString() ==
          QStringLiteral("specified-steps");
    if (available && blend_spacing_ && blend_selected && field.id == core::kBlendDistance)
      available = blend_spacing_->currentData().toString() ==
          QStringLiteral("specified-distance");
    if (available && blend_draw_order_ && field.id == core::kBlendDrawOrderSeed)
      available = blend_selected && blend_draw_order_->currentData().toString() == QStringLiteral("random");
    field.control->setVisible(available);
    if (!available) continue;
    ++visible;
    if (section_timings) timer.start();
    if (field.key) field.key->refresh();
    if (section_timings) { key_ms += timer.nsecsElapsed() / 1e6; timer.restart(); }
    auto* editor = field.control->editor();
    editor->setFieldLabel(field.id == "primitive.pattern.gap_x" ? QStringLiteral("Gap X")
        : field.id == "primitive.pattern.gap_y" ? QStringLiteral("Y")
        : field.id == core::kPrimitiveGridXSegments ? QStringLiteral("Segments X")
        : field.id == core::kPrimitiveGridSpacingX ? QStringLiteral("Spacing X")
        : field.id == core::kPrimitiveGridYSegments || field.id == core::kPrimitiveGridSpacingY ||
              field.id == core::kPrimitiveGridRandomOffsetY ? QStringLiteral("Y")
        : field.id == "camera.f_stop" ? QStringLiteral("f/")
        : perspective_field_label(field.id, QString::fromStdString(found->label)));
    if (editor_.session.inspected_selection().primary && !field.id.starts_with("dimension.")) {
      if (const auto* primitive = editor_.session.document().find_primitive(
              *editor_.session.inspected_selection().primary)) {
        double authored_default = editor->defaultValue();
        switch (primitive->kind) {
          case core::PrimitiveKind::rectangle:
            if (field.id == core::kPrimitiveWidth) authored_default = 320.0;
            else if (field.id == core::kPrimitiveHeight) authored_default = 240.0;
            break;
          case core::PrimitiveKind::pattern_grid:
            if (field.id == core::kPrimitiveWidth || field.id == core::kPrimitiveHeight)
              authored_default = 400.0;
            break;
          case core::PrimitiveKind::tetromino:
            if (field.id == core::kPrimitiveSize) authored_default = 80.0;
            else if (field.id == core::kPrimitiveCornerRadius) authored_default = 0.0;
            break;
          case core::PrimitiveKind::speech_bubble:
            if (field.id == core::kPrimitiveWidth) authored_default = 240.0;
            else if (field.id == core::kPrimitiveHeight) authored_default = 150.0;
            else if (field.id == core::kPrimitiveCornerRadius) authored_default = 24.0;
            else if (field.id == core::kPrimitiveSkew) authored_default = -35.0;
            else if (field.id == core::kPrimitiveStartAngle) authored_default = -80.0;
            else if (field.id == core::kPrimitiveTopWidth) authored_default = 60.0;
            else if (field.id == core::kPrimitiveHeadLength) authored_default = 55.0;
            break;
          case core::PrimitiveKind::heart:
            if (field.id == core::kPrimitiveWidth) authored_default = 220.0;
            else if (field.id == core::kPrimitiveHeight) authored_default = 190.0;
            else if (field.id == core::kPrimitiveInnerRadius) authored_default = 55.0;
            else if (field.id == core::kPrimitiveCornerRadius) authored_default = 12.0;
            break;
          case core::PrimitiveKind::cloud:
            if (field.id == core::kPrimitiveWidth) authored_default = 260.0;
            else if (field.id == core::kPrimitiveHeight) authored_default = 160.0;
            else if (field.id == core::kPrimitivePointCount) authored_default = 8.0;
            else if (field.id == core::kPrimitiveInnerRadius) authored_default = 0.18;
            else if (field.id == core::kPrimitiveCornerRadius) authored_default = 28.0;
            else if (field.id == core::kPrimitiveSeed) authored_default = 1.0;
            break;
          case core::PrimitiveKind::crescent:
            if (field.id == core::kPrimitiveRadius) authored_default = 120.0;
            else if (field.id == core::kPrimitiveInnerRadius) authored_default = 95.0;
            else if (field.id == core::kPrimitiveSkew) authored_default = 45.0;
            break;
          case core::PrimitiveKind::teardrop:
            if (field.id == core::kPrimitiveWidth) authored_default = 160.0;
            else if (field.id == core::kPrimitiveHeight) authored_default = 240.0;
            else if (field.id == core::kPrimitiveSkew) authored_default = 0.0;
            else if (field.id == core::kPrimitiveCornerRadius) authored_default = 18.0;
            break;
          case core::PrimitiveKind::rose:
            authored_default = field.id == core::kPrimitiveRadius ? 120.0
                : field.id == core::kPrimitiveRoseNumerator ? 5.0
                : field.id == core::kPrimitiveRoseDenominator ? 1.0 : 0.0;
            break;
          case core::PrimitiveKind::maurer_rose:
            authored_default = field.id == core::kPrimitiveRadius ? 120.0
                : field.id == core::kPrimitiveMaurerRoseN ? 7.0
                : field.id == core::kPrimitiveMaurerRoseD ? 29.0 : 0.0;
            break;
          case core::PrimitiveKind::lissajous:
            authored_default = field.id == core::kPrimitiveWidth ||
                field.id == core::kPrimitiveHeight ? 240.0
                : field.id == core::kPrimitiveLissajousFrequencyX ? 3.0
                : field.id == core::kPrimitiveLissajousFrequencyY ? 2.0 : 90.0;
            break;
          case core::PrimitiveKind::hypocycloid:
            authored_default = field.id == core::kPrimitiveRadius ? 120.0
                : field.id == core::kPrimitiveHypocycloidCusps ? 7.0
                : field.id == core::kPrimitiveHypocycloidLevels ? 5.0 : 0.0;
            break;
          case core::PrimitiveKind::fractal_curve:
            authored_default = field.id == core::kPrimitiveWidth ||
                field.id == core::kPrimitiveHeight ? 240.0
                : field.id == core::kPrimitiveFractalOrder ? 3.0 : 0.0;
            break;
          case core::PrimitiveKind::grid:
            if (field.id == core::kPrimitiveWidth ||
                field.id == core::kPrimitiveHeight) authored_default = 160.0;
            else if (field.id == core::kPrimitiveGridXSegments ||
                     field.id == core::kPrimitiveGridYSegments) authored_default = 4.0;
            else if (field.id == core::kPrimitiveGridSpacingX ||
                     field.id == core::kPrimitiveGridSpacingY) authored_default = 40.0;
            else if (field.id == core::kPrimitiveSeed) authored_default = 1.0;
            else authored_default = 0.0;
            break;
          default: break;
        }
        if (const auto* spec = core::pattern_grid_property(field.id))
          authored_default = spec->read(core::PatternGridIntent{});
        if (const auto* spec = core::qr_code_property(field.id))
          authored_default = std::get<double>(spec->read(core::QrCodeIntent{}));
        if (const auto* spec = core::barcode_property(field.id))
          authored_default = std::get<double>(spec->read(core::BarcodeIntent{}));
        editor->setDefaultValue(authored_default);
        if (const auto* spec = core::pattern_grid_property(field.id)) {
          editor->setRange(spec->minimum, spec->maximum);
          editor->setSingleStep(spec->step);
          editor->setScrubStep(spec->step);
        } else if (const auto* spec = core::barcode_property(field.id)) {
          if (field.id == "primitive.barcode.height") {
            auto range = core::barcode_height_range(primitive->barcode.read());
            bool first = true;
            for (const auto& id : editor_.session.inspected_selection().ordered) {
              const auto* shown = editor_.session.displayed_document().find_primitive(id);
              if (!shown || shown->kind != core::PrimitiveKind::barcode) {
                continue;
              }
              const auto candidate = core::barcode_height_range(shown->barcode.read());
              if (first) {
                range = candidate;
                first = false;
              } else {
                range.minimum = std::min(range.minimum, candidate.minimum);
                range.maximum = std::max(range.maximum, candidate.maximum);
              }
            }
            // Zero is the standard's automatic height; other values are clamped
            // into the limits when edited.
            editor->setRange(0.0, range.maximum);
            editor->setDefaultValue(range.resolved ? range.default_height : authored_default);
          } else if (const auto options = core::barcode_option_values(field.id, primitive->barcode.read())) {
            // A quantity option scrubs over its symbology's range; values below
            // the minimum return to automatic.
            editor->setRange(std::min<double>(options->automatic, options->minimum), options->maximum);
          } else {
            editor->setRange(spec->minimum, spec->maximum);
          }
          editor->setSingleStep(spec->step);
          editor->setScrubStep(spec->step);
        } else if (const auto* spec = core::qr_code_property(field.id)) {
          editor->setRange(spec->minimum, spec->maximum);
          editor->setSingleStep(spec->step);
          editor->setScrubStep(spec->step);
        } else if (field.id == core::kPrimitiveMaterialDisplacementScale ||
                   field.id == core::kPrimitiveMaterialDisplacementMidlevel) {
          const bool scale = field.id == core::kPrimitiveMaterialDisplacementScale;
          const double maximum = scale ? core::kMaterialMaximumDisplacementScale : 1.0;
          // setRange repaints even when the range is unchanged.
          if (editor->minimum() != 0.0 || editor->maximum() != maximum) editor->setRange(0.0, maximum);
          editor->setSingleStep(scale ? 1.0 : 0.01);
          editor->setScrubStep(scale ? 0.1 : 0.01);
        } else if (field.id == core::kPrimitiveInnerRadius &&
            primitive->kind == core::PrimitiveKind::cloud) {
          editor->setRange(0.0, 0.75);
          editor->setSingleStep(0.01);
          editor->setScrubStep(0.01);
        } else {
          const bool seed = field.id == core::kPrimitiveSeed;
          const bool count = field.id == core::kPrimitivePointCount;
          const bool grid_count = field.id == core::kPrimitiveGridXSegments ||
              field.id == core::kPrimitiveGridYSegments;
          const bool rose_ratio = field.id == core::kPrimitiveRoseNumerator ||
              field.id == core::kPrimitiveRoseDenominator;
          const bool maurer_parameter = field.id == core::kPrimitiveMaurerRoseN ||
              field.id == core::kPrimitiveMaurerRoseD;
          const bool frequency = field.id == core::kPrimitiveLissajousFrequencyX ||
              field.id == core::kPrimitiveLissajousFrequencyY ||
              field.id == core::kPrimitiveHypocycloidCusps || field.id == core::kPrimitiveHypocycloidLevels;
          const bool fractal_order = field.id == core::kPrimitiveFractalOrder;
          const double maximum = seed ? 4294967295.0 : count ? 1024.0
              : fractal_order ? core::kFractalCurveMaxOrder
              : maurer_parameter ? 360.0
              : primitive->kind == core::PrimitiveKind::maurer_rose &&
                  field.id == core::kPrimitiveStartAngle ? 36000.0
              : field.id == core::kPrimitiveHypocycloidLevels ? 62.0
              : rose_ratio || frequency ? 64.0
              : (field.id == core::kPrimitiveLissajousPhase || field.id == core::kPrimitiveHypocycloidPhase) ? 36000.0
              : grid_count ? 256.0
              : field.id == core::kPrimitiveGridRandomScale ? 1.0
              : field.id == core::kPrimitiveGridRandomScaleBias ? 1.0
              : field.id == core::kPrimitiveGridRandomRotation ? 360.0
              : 1000000.0;
          // setRange repaints even when the range is unchanged.
          if (editor->maximum() != maximum) editor->setRange(editor->minimum(), maximum);
          editor->setSingleStep(1.0);
          editor->setScrubStep(seed || count || grid_count || rose_ratio ||
              maurer_parameter || frequency || fractal_order ? 1.0 : 0.25);
        }
      }
    }
    set_numeric_mixed(*editor, found->mixed, found->common_value
        ? std::optional{std::get<double>(*found->common_value)} : std::nullopt);
    if (field.id == "filter_layer.reach" && !found->mixed) editor->setSpecialValueText(QStringLiteral("All"));
    if (field.id == "camera.focal_length" && field.control->parentWidget())
      if (auto* readout = field.control->parentWidget()->findChild<QLabel*>(QStringLiteral("camera.focal_length.solved"), Qt::FindDirectChildrenOnly))
        refresh_solved_focal_readout(*readout, *editor);
    if (section_timings) numeric_ms += timer.nsecsElapsed() / 1e6;
  }
  if (section_timings) {
    section_timings->insert("object_numeric_keys", key_ms);
    section_timings->insert("object_numeric_values", numeric_ms);
  }
  status_->setText(QStringLiteral("No object-specific properties for this selection"));
  status_->setVisible(visible == 0);
  refreshing_ = false;
}

void ObjectTypePropertiesPanel::add_number(QBoxLayout* layout, QString label, std::string_view id,
                double default_value, double minimum, bool integral) {
  if (!supports(id)) return;
  auto* numeric = new vecto::ui::NumericField(std::move(label), default_value);
  auto* field = numeric->editor();
  field->setObjectName(QStringLiteral("Object_") + QString::fromStdString(std::string(id)));
  field->setAccessibleName(QString::fromStdString(std::string(id)));
  const auto* recording_spec = core::recording_number_spec(id);
  const double maximum = recording_spec ? recording_spec->high : id == "recording.click_duration" ? 5.0 : id.starts_with("recording.") ? 100000.0
      : id == "filter_layer.reach" ? 9999.0 : id == core::kPrimitiveSeed ? 4294967295.0
      : (id == core::kPrimitiveMaurerRoseN || id == core::kPrimitiveMaurerRoseD) ? 360.0
      : (id == core::kPrimitiveRoseNumerator || id == core::kPrimitiveRoseDenominator) ? 64.0
      : (id == core::kPrimitiveLissajousFrequencyX || id == core::kPrimitiveLissajousFrequencyY) ? 64.0
      : id == core::kPrimitiveHypocycloidCusps ? 64.0
      : id == core::kPrimitiveHypocycloidLevels ? 62.0
      : id == core::kPrimitiveFractalOrder ? core::kFractalCurveMaxOrder
      : (id == core::kPrimitiveLissajousPhase || id == core::kPrimitiveHypocycloidPhase) ? 36000.0
      : id == core::kBlendIntermediateCount ? 998.0
      : (id == core::kBlendRangeStart || id == core::kBlendRangeEnd) ? 1.0
      : id == core::kBlendRangeOffset ? core::kBlendRangeOffsetLimit
      : id == core::kBlendDrawOrderSeed ? double(core::kGeneratedDrawOrderSeedMaximum)
      : (id == core::kPrimitiveGridXSegments ||
         id == core::kPrimitiveGridYSegments) ? 256.0
      : id == core::kPrimitiveGridRandomScale ? 1.0
      : id == core::kPrimitiveGridRandomScaleBias ? 1.0
      : id == core::kPrimitiveGridRandomRotation ? 360.0
      : id == core::kPrimitiveMaterialDisplacementScale ? core::kMaterialMaximumDisplacementScale
      : id == core::kPrimitiveMaterialDisplacementMidlevel ? 1.0
      : integral ? 1024.0 : 1000000.0;
  field->setRange(minimum, maximum);
  for (const auto& spec : core::kDimensionNumbers) if (id == spec.id) field->setRange(spec.minimum, spec.maximum);
  for (const auto& spec : core::kParticle3DNumbers) if (id == spec.id) field->setRange(spec.minimum, spec.maximum);
  field->setDecimals(integral ? 0 : id == core::kBlendDistance ? 6 : 3);
  const bool blend_range_number = id == core::kBlendRangeStart || id == core::kBlendRangeEnd ||
      id == core::kBlendRangeOffset;
  field->setSingleStep(id == "recording.click_duration" ? 0.05 : blend_range_number ? 0.01 : 1.0);
  if (id == "recording.click_duration") field->setScrubStep(0.01);
  if (recording_spec) { field->setSingleStep(recording_spec->step); field->setScrubStep(recording_spec->step); }
  field->setEditingCanceledCallback([this] { cancel(); });
  connect(field, &QDoubleSpinBox::valueChanged, this,
          [this, property = std::string(id), integral](double raw) {
    if (refreshing_) return;
    if (!editor_.session.transaction_active() &&
        !editor_.session.begin_transaction("Object Attributes").ok) return;
    const double value = integral ? std::round(raw) : raw;
    const auto result = editor_.properties.stream_properties({{property, value}});
    if (!result.ok) {
      failed_(QString::fromStdString(result.message));
      cancel();
    } else {
      preview_();
    }
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { commit(); });
  auto* key=authored_property_key(editor_,std::string(id),changed_,failed_,field,numeric,
      id.starts_with("particles3d.") || id.starts_with("primitive.") || id.starts_with("recording.") || id.starts_with("perspective.") || id.starts_with("camera.") ||
      id.starts_with("dimension.") || id.starts_with("filter_layer.") || (id.starts_with("bone.") && id != core::kBoneLength) ||
      blend_range_number);
  if(key) numeric->setLeadingWidget(key);
  fields_.push_back({std::string(id), numeric, key, integral});
  layout->addWidget(numeric);
}

void ObjectTypePropertiesPanel::commit() {
  if (!editor_.session.transaction_active()) return;
  const auto result = editor_.session.commit_transaction();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

void ObjectTypePropertiesPanel::cancel() {
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  changed_();
}

bool ObjectTypePropertiesPanel::supports(std::string_view id) const {
  return std::ranges::find(property_ids_, id) != property_ids_.end();
}

}  // namespace vecto::ui::windows
