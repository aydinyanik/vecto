#include "fill_settings_controls.hpp"
#include "pattern_membership.hpp"
#include "ui_theme.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

void FillSettingsControls::populateMaterialTypes(QComboBox& combo) {
  const auto add_type = [&](QString label, core::FillMaterialType type) {
    combo.addItem(std::move(label), static_cast<int>(type));
  };
  add_type(QStringLiteral("Solid"), core::FillMaterialType::solid);
  add_type(QStringLiteral("Linear"), core::FillMaterialType::linear_gradient);
  add_type(QStringLiteral("Radial"), core::FillMaterialType::radial_gradient);
  add_type(QStringLiteral("Conic"), core::FillMaterialType::conic_gradient);
  add_type(QStringLiteral("Diamond"), core::FillMaterialType::diamond_gradient);
  add_type(QStringLiteral("Free-form"), core::FillMaterialType::freeform_gradient);
  add_type(QStringLiteral("Noise"), core::FillMaterialType::noise);
  add_type(QStringLiteral("SDF"), core::FillMaterialType::sdf_gradient);
  add_type(QStringLiteral("Index"), core::FillMaterialType::index_gradient);
  add_type(QStringLiteral("Pattern"), core::FillMaterialType::pattern);
  add_type(QStringLiteral("Data"), core::FillMaterialType::data_gradient);
  add_type(QStringLiteral("Curvature"), core::FillMaterialType::curvature);
  add_type(QStringLiteral("Thickness"), core::FillMaterialType::thickness);
}

FillSettingsControls::FillSettingsControls(Callbacks callbacks, QWidget* parent)
  : QWidget(parent), callbacks_(std::move(callbacks)) {
  setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  set_themed_style_sheet(*this, neutral_theme_style(QStringLiteral(
      "#GradientCard,#NoiseCard{background:#191A17;border:1px solid #343630;border-radius:9px;}"
      "#GradientStopDetails{background:#151613;border:1px solid #2E302B;border-radius:8px;}"
      "#GradientCard QLabel,#GradientCard .QWidget,#NoiseCard QLabel,#NoiseCard .QWidget,"
      "#NoiseCard QCheckBox{background:transparent;}"
      "#GradientCard QPushButton{min-height:32px;background:#1D1E1B;border:1px solid #383A35;"
      "border-radius:7px;color:#D8D9D4;}"
      "#GradientCard QPushButton:hover{background:#292B26;border-color:#55584F;}")));
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(0, 4, 0, 4); root->setSpacing(10);
  auto* form = new QFormLayout; form->setContentsMargins(0, 0, 0, 0);
  type_ = new QComboBox(this);
  populateMaterialTypes(*type_);
  type_->setObjectName(QStringLiteral("FillMaterialType"));
  type_->setAccessibleName(QStringLiteral("Fill material type"));
  mapping_ = new QComboBox(this);
  mapping_->addItem(QStringLiteral("Object Bounds"),
                    static_cast<int>(core::MappingSpace::object_bounds));
  mapping_->addItem(QStringLiteral("Canvas"), static_cast<int>(core::MappingSpace::world));
  mapping_->setObjectName(QStringLiteral("FillMappingSpace"));
  mapping_->setAccessibleName(QStringLiteral("Fill mapping space"));
  solid_color_ = new CompactAppearanceColorControl(
      QStringLiteral("Fill"), false, callbacks_.solid_color, this);
  solid_color_->setObjectName(QStringLiteral("FillPopoverColorSampler"));
  form->addRow(QStringLiteral("Type"), type_);
  type_label_=form->labelForField(type_);
  form->addRow(QStringLiteral("Color"), solid_color_);
  solid_color_label_=form->labelForField(solid_color_);
  form->addRow(QStringLiteral("Mapping"), mapping_);
  mapping_label_ = form->labelForField(mapping_);
  interpolation_ = gradient_interpolation_combo(this);
  interpolation_->setObjectName(QStringLiteral("FillGradientInterpolation"));
  interpolation_row_ = new QWidget(this);
  auto* interpolation_layout = new QHBoxLayout(interpolation_row_);
  interpolation_layout->setContentsMargins(0, 0, 0, 0);
  interpolation_layout->addWidget(interpolation_, 1);
  longest_hue_route_ = gradient_hue_route_button(interpolation_row_);
  longest_hue_route_->setObjectName(QStringLiteral("FillGradientLongestHueRoute"));
  interpolation_layout->addWidget(longest_hue_route_);
  form->addRow(QStringLiteral("Interpolation"), interpolation_row_);
  interpolation_label_ = form->labelForField(interpolation_row_);
  mapping_form_=form;
  root->addLayout(form);

  gradient_card_ = new QFrame(this);
  gradient_card_->setObjectName(QStringLiteral("GradientCard"));
  auto* gradient = new QVBoxLayout(gradient_card_);
  gradient->setContentsMargins(10, 10, 10, 10); gradient->setSpacing(8);
  auto* heading = new QHBoxLayout;
  auto* title = gradient_title_ = new QLabel(QStringLiteral("GRADIENT"), gradient_card_);
  title->setProperty("attributeGroupTitle", true);
  title->setAccessibleName(QStringLiteral("Gradient"));
  key_count_ = new QLabel(gradient_card_); key_count_->setAlignment(Qt::AlignRight);
  heading->addWidget(title); heading->addStretch(); heading->addWidget(key_count_);
  gradient->addLayout(heading);
  auto* spread_row = new QFormLayout;
  material_form_=spread_row;
  spread_ = new QComboBox(gradient_card_);
  spread_->addItem(QStringLiteral("Pad"), static_cast<int>(core::GradientExtendMode::pad));
  spread_->addItem(QStringLiteral("Reflect"), static_cast<int>(core::GradientExtendMode::reflect));
  spread_->addItem(QStringLiteral("Repeat"), static_cast<int>(core::GradientExtendMode::repeat));
  spread_->setObjectName(QStringLiteral("FillGradientSpread"));
  spread_->setAccessibleName(QStringLiteral("Gradient spread mode"));
  sdf_source_ = new ObjectReferencePicker(
      {callbacks_.sdf_source, callbacks_.object_name,
       callbacks_.object_at_global}, gradient_card_);
  sdf_distance_ = scrub_field(gradient_card_, 0.001, 1000000.0, 3);
  sdf_distance_->setValue(50.0);
  sdf_distance_->setDefaultValue(50.0);
  sdf_distance_->setSingleStep(1.0);
  sdf_distance_->setScrubStep(1.0);
  sdf_distance_->setObjectName(QStringLiteral("FillSdfDistance"));
  sdf_distance_->setAccessibleName(QStringLiteral("SDF gradient distance"));
  sdf_pivot_ = new QComboBox(gradient_card_);
  sdf_pivot_->addItem(QStringLiteral("Source Center"),
                      static_cast<int>(core::SdfPivotMode::source_center));
  sdf_pivot_->addItem(QStringLiteral("Fill Center"),
                      static_cast<int>(core::SdfPivotMode::fill_center));
  sdf_pivot_->setObjectName(QStringLiteral("FillSdfPivot"));
  sdf_pivot_->setAccessibleName(QStringLiteral("SDF transform pivot"));
  sdf_scale_mode_ = new QComboBox(gradient_card_);
  sdf_scale_mode_->addItem(QStringLiteral("Normal Measured"),
                           static_cast<int>(core::SdfScaleMode::euclidean));
  sdf_scale_mode_->addItem(QStringLiteral("Anisotropic"),
                           static_cast<int>(core::SdfScaleMode::anisotropic));
  sdf_scale_mode_->setObjectName(QStringLiteral("FillSdfScaleMode"));
  sdf_scale_mode_->setAccessibleName(QStringLiteral("SDF scale measurement mode"));
  const core::FillMaterialIntent defaults;
  bind_combo_default(type_, type_->findData(static_cast<int>(defaults.type)));
  bind_combo_default(mapping_, mapping_->findData(static_cast<int>(defaults.mapping_space)));
  bind_combo_default(spread_, 0); // GradientExtendMode::pad
  bind_combo_default(interpolation_, interpolation_->findData(static_cast<int>(defaults.interpolation)));
  bind_combo_default(sdf_pivot_, sdf_pivot_->findData(static_cast<int>(defaults.sdf_pivot)));
  bind_combo_default(sdf_scale_mode_, sdf_scale_mode_->findData(static_cast<int>(defaults.sdf_scale_mode)));
  const auto transform_field = [&](QString name, QString accessible, double low,
                                   double high, double initial, double step) {
    auto* field = scrub_field(gradient_card_, low, high, 3);
    field->setValue(initial); field->setDefaultValue(initial);
    field->setSingleStep(step); field->setScrubStep(step);
    field->setObjectName(std::move(name)); field->setAccessibleName(std::move(accessible));
    return field;
  };
  index_reverse_=new MixedStateCheckBox(QStringLiteral("Reverse Direction"),gradient_card_);
  index_reverse_->setObjectName(QStringLiteral("FillGradientIndexReverse"));
  index_reverse_->setAccessibleName(QStringLiteral("Fill Index gradient reverse direction"));
  initialize_property(index_reverse_,false);
  data_channel_ = new QComboBox(gradient_card_);
  for (const auto& [label, channel] : std::initializer_list<std::pair<QString, core::DataGradientChannel>>{
           {QStringLiteral("Speed"), core::DataGradientChannel::speed},
           {QStringLiteral("Vorticity"), core::DataGradientChannel::vorticity},
           {QStringLiteral("Age"), core::DataGradientChannel::age},
           {QStringLiteral("Depth"), core::DataGradientChannel::depth},
           {QStringLiteral("Foam"), core::DataGradientChannel::foam}})
    data_channel_->addItem(label, static_cast<int>(channel));
  data_channel_->setObjectName(QStringLiteral("FillDataChannel"));
  data_channel_->setAccessibleName(QStringLiteral("Data Gradient channel"));
  data_channel_->setToolTip(QStringLiteral(
      "Value that picks the ramp color: Speed (units/s), Vorticity (spin per second, counter-clockwise "
      "positive), Age (s), Depth below the surface (units) or Foam (0-1). Fluid surfaces and grains provide it."));
  bind_combo_default(data_channel_, data_channel_->findData(static_cast<int>(defaults.data_channel)));
  data_low_ = transform_field(QStringLiteral("FillDataLow"), QStringLiteral("Data Gradient minimum"),
      -1000000.0, 1000000.0, defaults.data_low, 0.1);
  data_high_ = transform_field(QStringLiteral("FillDataHigh"), QStringLiteral("Data Gradient maximum"),
      -1000000.0, 1000000.0, defaults.data_high, 0.1);
  data_low_->setToolTip(QStringLiteral("Channel value at the start of the ramp"));
  data_high_->setToolTip(QStringLiteral("Channel value at the end of the ramp"));
  data_auto_ = new QPushButton(QStringLiteral("Auto Range"), gradient_card_);
  data_auto_->setObjectName(QStringLiteral("FillDataAutoRange"));
  data_auto_->setToolTip(QStringLiteral("Fit Min and Max to the channel's values at the current frame"));
  sdf_offset_x_ = transform_field(QStringLiteral("FillSdfOffsetX"),
      QStringLiteral("SDF transform offset X"), -1000000.0, 1000000.0, 0.0, 1.0);
  sdf_offset_y_ = transform_field(QStringLiteral("FillSdfOffsetY"),
      QStringLiteral("SDF transform offset Y"), -1000000.0, 1000000.0, 0.0, 1.0);
  sdf_pivot_x_ = transform_field(QStringLiteral("FillSdfPivotOffsetX"),
      QStringLiteral("SDF pivot offset X"), -1000000.0, 1000000.0, 0.0, 1.0);
  sdf_pivot_y_ = transform_field(QStringLiteral("FillSdfPivotOffsetY"),
      QStringLiteral("SDF pivot offset Y"), -1000000.0, 1000000.0, 0.0, 1.0);
  sdf_rotation_ = transform_field(QStringLiteral("FillSdfRotation"),
      QStringLiteral("SDF transform rotation"), -360000.0, 360000.0, 0.0, 1.0);
  sdf_scale_x_ = transform_field(QStringLiteral("FillSdfScaleX"),
      QStringLiteral("SDF transform scale X"), 0.001, 1000.0, 1.0, 0.01);
  sdf_scale_y_ = transform_field(QStringLiteral("FillSdfScaleY"),
      QStringLiteral("SDF transform scale Y"), 0.001, 1000.0, 1.0, 0.01);
  const auto pair = [&](vecto::ui::ScrubbableDoubleSpinBox* x,
                        vecto::ui::ScrubbableDoubleSpinBox* y) {
    auto* container = new QWidget(gradient_card_);
    auto* layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
    x->setPrefix(QStringLiteral("X")); y->setPrefix(QStringLiteral("Y"));
    layout->addWidget(x); layout->addWidget(y); return container;
  };
  sdf_offset_row_ = pair(sdf_offset_x_, sdf_offset_y_);
  sdf_pivot_offset_row_ = pair(sdf_pivot_x_, sdf_pivot_y_);
  sdf_scale_row_ = pair(sdf_scale_x_, sdf_scale_y_);
  pattern_source_ = new ObjectReferencePicker(
      {callbacks_.pattern_source, callbacks_.object_name, callbacks_.object_at_global}, gradient_card_);
  pattern_source_->setObjectName(QStringLiteral("FillPatternSource"));
  pattern_mapping_ = new QComboBox(gradient_card_);
  pattern_mapping_->addItem(QStringLiteral("Object"), static_cast<int>(core::PatternPaintMapping::object));
  pattern_mapping_->addItem(QStringLiteral("Canvas"), static_cast<int>(core::PatternPaintMapping::canvas));
  pattern_mapping_->setObjectName(QStringLiteral("FillPatternMapping"));
  pattern_mapping_->setAccessibleName(QStringLiteral("Pattern fill mapping"));
  bind_combo_default(pattern_mapping_, 0);
  pattern_offset_x_ = transform_field(QStringLiteral("FillPatternOffsetX"),
      QStringLiteral("Pattern offset X"), -1000000.0, 1000000.0, 0.0, 1.0);
  pattern_offset_y_ = transform_field(QStringLiteral("FillPatternOffsetY"),
      QStringLiteral("Pattern offset Y"), -1000000.0, 1000000.0, 0.0, 1.0);
  pattern_scale_ = transform_field(QStringLiteral("FillPatternScale"),
      QStringLiteral("Pattern scale"), 0.001, 1000.0, 1.0, 0.01);
  pattern_rotation_ = transform_field(QStringLiteral("FillPatternRotation"),
      QStringLiteral("Pattern rotation"), -360000.0, 360000.0, 0.0, 1.0);
  pattern_offset_row_ = pair(pattern_offset_x_, pattern_offset_y_);
  auto* direction_row = new QHBoxLayout; direction_row->setSpacing(6);
  spread_label_ = new QLabel(QStringLiteral("Spread"), gradient_card_);
  direction_row->addWidget(spread_label_);
  direction_row->addWidget(spread_, 1);
  direction_row->addWidget(index_reverse_);
  ramp_window_ = new GradientRampWindowControls({callbacks_.material_changed, callbacks_.begin_gesture,
      callbacks_.finish_gesture, callbacks_.cancel_gesture}, QStringLiteral("FillGradient"), gradient_card_);
  direction_row->addWidget(ramp_window_->spacingButton());
  spread_row->addRow(direction_row);
  spread_row->addRow(ramp_window_);
  spread_row->addRow(QStringLiteral("Channel"), data_channel_);
  data_channel_label_ = spread_row->labelForField(data_channel_);
  spread_row->addRow(QStringLiteral("Min"), data_low_);
  data_low_label_ = spread_row->labelForField(data_low_);
  spread_row->addRow(QStringLiteral("Max"), data_high_);
  data_high_label_ = spread_row->labelForField(data_high_);
  spread_row->addRow(data_auto_);
  spread_row->addRow(QStringLiteral("Source"), sdf_source_);
  sdf_source_label_ = spread_row->labelForField(sdf_source_);
  spread_row->addRow(QStringLiteral("Distance"), sdf_distance_);
  sdf_distance_label_ = spread_row->labelForField(sdf_distance_);
  spread_row->addRow(QStringLiteral("Pivot"), sdf_pivot_);
  sdf_pivot_label_ = spread_row->labelForField(sdf_pivot_);
  spread_row->addRow(QStringLiteral("Pivot Offset"), sdf_pivot_offset_row_);
  sdf_pivot_offset_label_ = spread_row->labelForField(sdf_pivot_offset_row_);
  spread_row->addRow(QStringLiteral("Offset"), sdf_offset_row_);
  sdf_offset_label_ = spread_row->labelForField(sdf_offset_row_);
  spread_row->addRow(QStringLiteral("Rotation"), sdf_rotation_);
  sdf_rotation_label_ = spread_row->labelForField(sdf_rotation_);
  spread_row->addRow(QStringLiteral("Scale"), sdf_scale_row_);
  sdf_scale_label_ = spread_row->labelForField(sdf_scale_row_);
  spread_row->addRow(QStringLiteral("Scale Mode"), sdf_scale_mode_);
  sdf_scale_mode_label_ = spread_row->labelForField(sdf_scale_mode_);
  curvature_ = new FillCurvatureControls({callbacks_.material_changed, callbacks_.begin_gesture, callbacks_.finish_gesture,
      callbacks_.cancel_gesture, callbacks_.curvature_source, callbacks_.curvature_occluders, callbacks_.object_name,
      callbacks_.object_at_global}, gradient_card_);
  spread_row->addRow(curvature_);
  thickness_ = new FillThicknessControls({callbacks_.material_changed, callbacks_.begin_gesture, callbacks_.finish_gesture,
      callbacks_.cancel_gesture, callbacks_.thickness_source, callbacks_.object_name, callbacks_.object_at_global}, gradient_card_);
  spread_row->addRow(thickness_);
  spread_row->addRow(QStringLiteral("Pattern"), pattern_source_);
  pattern_source_label_ = spread_row->labelForField(pattern_source_);
  spread_row->addRow(QStringLiteral("Mapping"), pattern_mapping_);
  pattern_mapping_label_ = spread_row->labelForField(pattern_mapping_);
  spread_row->addRow(QStringLiteral("Offset"), pattern_offset_row_);
  pattern_offset_label_ = spread_row->labelForField(pattern_offset_row_);
  spread_row->addRow(QStringLiteral("Scale"), pattern_scale_);
  pattern_scale_label_ = spread_row->labelForField(pattern_scale_);
  spread_row->addRow(QStringLiteral("Rotation"), pattern_rotation_);
  pattern_rotation_label_ = spread_row->labelForField(pattern_rotation_);
  gradient->addLayout(spread_row);
  auto* actions = new QHBoxLayout; actions->setSpacing(6);
  even_ = action_button(QStringLiteral("Even"), QStringLiteral("Space all keys evenly"));
  reverse_ = action_button(QStringLiteral("Reverse"), QStringLiteral("Reverse gradient keys"));
  double_ = action_button(QStringLiteral("Double"), QStringLiteral("Repeat the gradient twice"));
  actions->addWidget(even_); actions->addWidget(reverse_); actions->addWidget(double_);
  gradient->addLayout(actions);
  gradient_actions_ = actions;
  ramp_ = new GradientRampControl(GradientRampControl::Callbacks{
      .selected = [this](const core::Uuid& id) {
        select_stop(id);
        if (callbacks_.show_handles) callbacks_.show_handles();
      },
      .inserted = [this](double offset, core::Color color) {
        if (callbacks_.add_stop) callbacks_.add_stop(offset, color);
      },
      .begin_move = [this] {
        return callbacks_.begin_gesture && callbacks_.begin_gesture();
      },
      .preview_move = [this](const core::Uuid& id, double offset) {
        if (callbacks_.move_stop) callbacks_.move_stop(id, offset);
      },
      .removed = [this](const core::Uuid& id) {
        if (callbacks_.delete_stop) callbacks_.delete_stop(id);
      },
      .finish_move = [this] {
        if (callbacks_.finish_gesture) callbacks_.finish_gesture();
      },
      .cancel_move = [this] {
        if (callbacks_.cancel_gesture) callbacks_.cancel_gesture();
      },
      .changed = callbacks_.gradient_value,
      .preview_midpoint = [this](const core::Uuid& id, double midpoint) {
        if (callbacks_.midpoint_stop) callbacks_.midpoint_stop(id, midpoint);
      }}, gradient_card_);
  sampling_ = new GradientSamplingControls(ramp_, {callbacks_.sample, callbacks_.cleanup,
      callbacks_.begin_gesture, callbacks_.finish_gesture, callbacks_.cancel_gesture}, gradient_card_);
  gradient->addWidget(sampling_);

  stop_details_ = new QFrame(gradient_card_);
  stop_details_->setObjectName(QStringLiteral("GradientStopDetails"));
  auto* details = new QVBoxLayout(stop_details_);
  details->setContentsMargins(10, 8, 10, 10); details->setSpacing(7);
  stop_heading_ = new QHBoxLayout;
  auto* stop_heading = stop_heading_; stop_heading->setSpacing(7);
  stop_title_ = new QLabel(stop_details_);
  stop_color_ = new CompactAppearanceColorControl(
      QStringLiteral("Gradient Key"), false,
      {[this] { return callbacks_.begin_gesture && callbacks_.begin_gesture(); },
       [this](core::Color color) {
         if (callbacks_.color_stop && !selected_stop_.text().empty())
           callbacks_.color_stop(selected_stop_, color);
       },
       [this] { if (callbacks_.finish_gesture) callbacks_.finish_gesture(); },
       [this] { if (callbacks_.cancel_gesture) callbacks_.cancel_gesture(); }, {}},
      stop_details_);
  stop_color_->setObjectName(QStringLiteral("GradientStopColorSampler"));
  stop_color_->setDefaultValue(core::GradientStop{}.color);
  delete_stop_ = new QPushButton(stop_details_);
  set_icon_button(delete_stop_, u"trash-2", QStringLiteral("Delete selected gradient key"),
                  {16, 16});
  delete_stop_->setFixedSize(30, 30);
  stop_heading->addWidget(stop_title_);
  stop_heading->addWidget(stop_color_, 1);
  stop_heading->addWidget(delete_stop_);
  details->addLayout(stop_heading);
  stop_values_ = new QHBoxLayout;
  auto* values = stop_values_; values->setSpacing(7);
  opacity_ = percentage_field(QStringLiteral("Opacity"));
  opacity_->setDefaultValue(100.0);
  location_ = percentage_field(QStringLiteral("Location"));
  location_->setObjectName(QStringLiteral("FillGradientStopLocation"));
  opacity_->setObjectName(QStringLiteral("FillGradientStopOpacity"));
  values->addWidget(opacity_); values->addWidget(location_); details->addLayout(values);
  stop_shape_ = new QHBoxLayout;
  stop_shape_->setSpacing(7);
  stop_interpolation_ = gradient_stop_interpolation_combo(stop_details_);
  stop_interpolation_->setObjectName(QStringLiteral("FillGradientStopInterpolation"));
  midpoint_ = gradient_stop_midpoint_field(stop_details_);
  midpoint_->setObjectName(QStringLiteral("FillGradientStopMidpoint"));
  // Match the Opacity and Location fields above, which name themselves by prefix.
  midpoint_->setFieldLabel({});
  midpoint_->setPrefix(QStringLiteral("Midpoint  "));
  midpoint_->setSuffix(QStringLiteral("%"));
  stop_shape_->addWidget(stop_interpolation_, 1);
  stop_shape_->addWidget(midpoint_, 1);
  details->addLayout(stop_shape_);
  gradient->addWidget(stop_details_);
  root->addWidget(gradient_card_);

  noise_card_ = new QFrame(this); noise_card_->setObjectName(QStringLiteral("NoiseCard"));
  auto* noise = new QVBoxLayout(noise_card_); noise->setContentsMargins(10,10,10,10);
  root->addWidget(noise_card_);
  warning_ = new QLabel(this); warning_->setWordWrap(true);
  warning_->setObjectName(QStringLiteral("FillMaterialWarning")); root->addWidget(warning_);
  wire_controls();
}

CompactAppearanceColorControl* FillSettingsControls::solidColorControl() const { return solid_color_; }

void FillSettingsControls::configureAnimation(core::EditorServices& editor, StopAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed) {
  stop_color_->configureExposure(editor, [this, addresses] { return addresses(selected_stop_, "color"); },
      changed, failed);
  const auto add=[&](QBoxLayout* row,int index,QString label,std::string field,ui::ScrubbableDoubleSpinBox* numeric=nullptr) {
    auto* key=component_key(editor,label,[this,addresses,field]{return addresses(selected_stop_,field);},changed,failed,stop_details_,numeric ? static_cast<QWidget*>(numeric) : stop_color_);
    row->insertWidget(index,key,0,Qt::AlignVCenter); animation_keys_.push_back(key);
  };
  add(stop_heading_,0,QStringLiteral("Stop Color"),"color");
  const auto alpha=core::color_component_animation_property("color",core::ColorAnimationComponent::alpha);
  add(stop_values_,0,QStringLiteral("Stop Opacity"),alpha,opacity_);
  add(stop_values_,2,QStringLiteral("Stop Location"),"offset",location_);
  add(stop_shape_,1,QStringLiteral("Stop Midpoint"),"midpoint",midpoint_);
  auto* interpolation_key=component_key(editor,QStringLiteral("Stop Interpolation"),
      [this,addresses]{return addresses(selected_stop_,"interpolation");},changed,failed,stop_details_,stop_interpolation_);
  stop_shape_->insertWidget(0,interpolation_key,0,Qt::AlignVCenter);
  animation_keys_.push_back(interpolation_key);
  opacity_refresh_=[this,&editor,addresses,alpha] {
    show_component_numeric_mixed(*opacity_,editor.session.displayed_document(),addresses(selected_stop_,alpha),100.0);
  };
}

void FillSettingsControls::configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider fields,
    StopAddresses addresses, std::function<void()> changed, std::function<void(QString)> failed) {
  gradient_link_ = bind_gradient_swatch_link(editor, *ramp_, *gradient_actions_, std::move(fields),
      [addresses](const core::Uuid& stop) { return addresses(stop, "color"); }, std::move(changed), std::move(failed));
}

void FillSettingsControls::configureNoiseAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed,std::function<void()> preview) {
  noise_values_=[&editor,addresses] {
    std::vector<core::ScalarNoiseSettings> result;
    for(const auto& address:addresses("frequency")) {
      auto field=std::string_view(address.property);
      if(const auto* noise=core::material_noise_animation_target(editor.session.displayed_document(),address.owner,field)) result.push_back(*noise);
    }
    return result;
  };
  noise_in_pattern_ = [&editor, addresses] {
    const auto& document = editor.session.displayed_document();
    return std::ranges::any_of(addresses("seamless"), [&](const auto& address) {
      return appearance_owner_wraps(document, address.owner);
    });
  };
  bind_noise_=[this,&editor,addresses,changed,failed,preview] {
    noise_remap_=new CanonicalNoiseRemapControl(editor,addresses,changed,preview,failed,noise_card_);
    static_cast<QVBoxLayout*>(noise_card_->layout())->addWidget(noise_remap_);
    bind_noise_animation(*noise_settings_,editor,addresses,changed,failed);
  };
  if(noise_settings_) bind_noise_();
}

// The noise editor and its remap are built with the first Noise entry.
void FillSettingsControls::ensure_noise_settings() {
  if(noise_settings_) return;
  noise_settings_=new NoiseSettingsControl({callbacks_.begin_gesture,
    [this](const core::ScalarNoiseSettings&) {
      if(callbacks_.material_changed) callbacks_.material_changed({.noise_settings=noise_settings_->changedProperties()});
    },callbacks_.finish_gesture,callbacks_.cancel_gesture},noise_card_);
  noise_settings_->findChild<QWidget*>("NoiseSeed")->setObjectName("FillNoiseSeed");
  noise_settings_->findChild<QWidget*>("NoiseScale")->setObjectName("FillNoiseScale");
  static_cast<QVBoxLayout*>(noise_card_->layout())->addWidget(noise_settings_);
  if(bind_noise_) bind_noise_();
}

void FillSettingsControls::configureFreeform(core::EditorServices& editor, FreeformGradientControls::Target target,
    std::function<void()> changed, std::function<void()> preview, std::function<void(QString)> failed) {
  freeform_ = new FreeformGradientControls(editor, std::move(target), std::move(changed),
      std::move(preview), std::move(failed), this);
  static_cast<QVBoxLayout*>(layout())->addWidget(freeform_);
}

void FillSettingsControls::setEntry(const core::AppearanceEntry* entry) {
  if (freeform_) freeform_->refresh();
  sampling_->setEntry(entry, false);
  if (gradient_link_) gradient_link_->refresh();
  const bool visible = entry && entry->kind == core::AppearanceEntryKind::fill;
  setVisible(visible); if (!visible) return;
  refreshing_ = true;
  const bool legacy_noise = entry->material.type == core::FillMaterialType::perlin_fbm ||
      entry->material.type == core::FillMaterialType::worley;
  type_->setCurrentIndex(type_->findData(static_cast<int>(legacy_noise
      ? core::FillMaterialType::noise : entry->material.type)));
  mapping_->setCurrentIndex(mapping_->findData(static_cast<int>(entry->material.mapping_space)));
  const bool solid = entry->material.type == core::FillMaterialType::solid;
  const bool sdf = entry->material.type == core::FillMaterialType::sdf_gradient;
  const bool index = entry->material.type == core::FillMaterialType::index_gradient;
  solid_color_->setVisible(solid); solid_color_label_->setVisible(solid);
  solid_color_->setColor(entry->color);
  solid_color_->setEntryState(true, entry->enabled);
  const bool noise = legacy_noise || entry->material.type == core::FillMaterialType::noise;
  const bool freeform = entry->material.type == core::FillMaterialType::freeform_gradient;
  const bool data = entry->material.type == core::FillMaterialType::data_gradient;
  const bool curvature = entry->material.type == core::FillMaterialType::curvature;
  const bool thickness = entry->material.type == core::FillMaterialType::thickness;
  const bool coordinate = !solid && !sdf && !index && !noise && !freeform && !data && !curvature && !thickness &&
      entry->material.type != core::FillMaterialType::pattern;
  mapping_->setVisible(coordinate);
  if (mapping_label_) mapping_label_->setVisible(coordinate);
  index_reverse_->setVisible(index); ramp_window_->spacingButton()->setVisible(index);
  ramp_window_->setWindow(core::gradient_ramp_window(entry->material), entry->material.index_spacing);
  index_reverse_->setTristate(false); index_reverse_->setChecked(entry->material.index_reverse);
  for (auto* widget : std::initializer_list<QWidget*>{data_channel_, data_low_, data_high_, data_auto_})
    widget->setVisible(data);
  for (auto* label : {data_channel_label_, data_low_label_, data_high_label_}) if (label) label->setVisible(data);
  data_channel_->setCurrentIndex(data_channel_->findData(static_cast<int>(entry->material.data_channel)));
  data_low_->setValue(entry->material.data_low); data_high_->setValue(entry->material.data_high);
  // Pattern paint reuses the card for its placement; it has no ramp.
  const bool pattern = entry->material.type == core::FillMaterialType::pattern;
  const bool ramp = !solid && !freeform && !pattern &&
      entry->material.type != core::FillMaterialType::unknown;
  gradient_card_->setVisible(ramp || pattern);
  gradient_title_->setText(pattern ? QStringLiteral("PATTERN") : QStringLiteral("GRADIENT"));
  for (auto* widget : std::initializer_list<QWidget*>{ramp_, sampling_, key_count_, even_, reverse_, double_})
    widget->setVisible(!pattern);
  pattern_source_->setVisible(pattern);
  pattern_source_->setReference(entry->material.pattern_source);
  for (auto* widget : std::initializer_list<QWidget*>{pattern_mapping_, pattern_offset_row_, pattern_scale_, pattern_rotation_})
    widget->setVisible(pattern);
  for (auto* label : {pattern_source_label_, pattern_mapping_label_, pattern_offset_label_, pattern_scale_label_,
                      pattern_rotation_label_})
    if (label) label->setVisible(pattern);
  pattern_mapping_->setCurrentIndex(pattern_mapping_->findData(static_cast<int>(entry->material.pattern_mapping)));
  pattern_offset_x_->setValue(entry->material.pattern_offset.x);
  pattern_offset_y_->setValue(entry->material.pattern_offset.y);
  pattern_scale_->setValue(entry->material.pattern_scale);
  pattern_rotation_->setValue(entry->material.pattern_rotation);
  interpolation_->setVisible(ramp || freeform);
  interpolation_row_->setVisible(ramp || freeform);
  if (interpolation_label_) interpolation_label_->setVisible(ramp || freeform);
  spread_->setCurrentIndex(spread_->findData(static_cast<int>(entry->material.extend)));
  interpolation_->setCurrentIndex(interpolation_->findData(static_cast<int>(entry->material.interpolation)));
  show_gradient_hue_route(longest_hue_route_, entry->material.longest_hue_route);
  ramp_->setInterpolation(entry->material.interpolation, entry->material.longest_hue_route);
  spread_->setVisible(!pattern);
  if (spread_label_) spread_label_->setVisible(!pattern);
  ramp_window_->setVisible(ramp && !noise);
  sdf_source_->setVisible(sdf);
  if (sdf_source_label_) sdf_source_label_->setVisible(sdf);
  curvature_->setVisible(curvature);
  curvature_->setMaterial(entry->material);
  thickness_->setVisible(thickness);
  thickness_->setMaterial(entry->material);
  sdf_source_->setReference(entry->material.sdf_source);
  sdf_distance_->setVisible(sdf);
  if (sdf_distance_label_) sdf_distance_label_->setVisible(sdf);
  sdf_distance_->setValue(entry->material.distance);
  for (auto* widget : {static_cast<QWidget*>(sdf_pivot_), sdf_pivot_offset_row_,
                       sdf_offset_row_, static_cast<QWidget*>(sdf_rotation_),
                       sdf_scale_row_, static_cast<QWidget*>(sdf_scale_mode_)})
    widget->setVisible(sdf);
  for (auto* label : {sdf_pivot_label_, sdf_pivot_offset_label_, sdf_offset_label_,
                      sdf_rotation_label_, sdf_scale_label_, sdf_scale_mode_label_})
    if (label) label->setVisible(sdf);
  sdf_pivot_->setCurrentIndex(sdf_pivot_->findData(
      static_cast<int>(entry->material.sdf_pivot)));
  sdf_scale_mode_->setCurrentIndex(sdf_scale_mode_->findData(
      static_cast<int>(entry->material.sdf_scale_mode)));
  sdf_offset_x_->setValue(entry->material.sdf_offset.x);
  sdf_offset_y_->setValue(entry->material.sdf_offset.y);
  sdf_pivot_x_->setValue(entry->material.sdf_pivot_offset.x);
  sdf_pivot_y_->setValue(entry->material.sdf_pivot_offset.y);
  sdf_rotation_->setValue(entry->material.sdf_rotation);
  sdf_scale_x_->setValue(entry->material.sdf_scale.x);
  sdf_scale_y_->setValue(entry->material.sdf_scale.y);
  key_count_->setText(QStringLiteral("%1 KEYS").arg(entry->material.stops.size()));
  current_stops_ = entry->material.stops;
  ramp_->setStops(current_stops_, selected_stop_.text().empty()
      ? std::nullopt : std::optional<core::Uuid>{selected_stop_});
  selected_stop_ = ramp_->selectedStop();
  update_selected_details();
  if (pattern) stop_details_->setVisible(false);
  double_->setEnabled(entry->material.stops.size() >= 2U &&
                      entry->material.stops.size() * 2U <= 256U);
  noise_card_->setVisible(noise);
  if(noise) {
    ensure_noise_settings();
    auto values=noise_values_ ? noise_values_() : std::vector<core::ScalarNoiseSettings>{};
    if(values.empty()) values.push_back(core::material_noise_settings(entry->material));
    noise_settings_->setMixedSettings(values);
    noise_settings_->setSeamlessAvailable(noise_in_pattern_ && noise_in_pattern_());
    if(noise_remap_) noise_remap_->refresh();
  }
  const bool unknown = entry->material.type == core::FillMaterialType::unknown;
  const bool unbound = pattern && !entry->material.pattern_source;
  const auto data_hint = data && callbacks_.data_hint ? callbacks_.data_hint() : QString{};
  warning_->setVisible(unknown || unbound || !data_hint.isEmpty() || (ramp && entry->material.stops.empty()));
  warning_->setText(unknown ? QStringLiteral("Unsupported material is preserved and transparent")
                    : unbound ? QStringLiteral("Choose a Pattern object; an unset Pattern renders transparent")
                    : !data_hint.isEmpty() ? data_hint
                            : QStringLiteral("Empty ramp renders transparent"));
  if(material_refresh_) material_refresh_();
  refreshing_ = false;
}

void FillSettingsControls::wire_controls() {
  connect(type_, &QComboBox::activated, this, [this](int index) {
    if (callbacks_.material_type) callbacks_.material_type(
        static_cast<core::FillMaterialType>(type_->itemData(index).toInt()));
  });
  connect(mapping_, &QComboBox::activated, this, [this](int index) {
    if (callbacks_.mapping_space) callbacks_.mapping_space(
        static_cast<core::MappingSpace>(mapping_->itemData(index).toInt()));
  });
  connect(spread_, &QComboBox::activated, this, [this](int index) {
    if (callbacks_.material_changed) {
      core::MaterialProperties properties;
      properties.extend = static_cast<core::GradientExtendMode>(spread_->itemData(index).toInt());
      callbacks_.material_changed(properties);
    }
  });
  connect(interpolation_, &QComboBox::activated, this, [this](int index) {
    if (!callbacks_.material_changed) return;
    core::MaterialProperties properties;
    properties.interpolation = static_cast<core::BlendColorSpace>(interpolation_->itemData(index).toInt());
    callbacks_.material_changed(properties);
  });
  connect(longest_hue_route_, &QToolButton::clicked, this, [this](bool checked) {
    if (!callbacks_.material_changed) return;
    core::MaterialProperties properties; properties.longest_hue_route = checked;
    callbacks_.material_changed(properties);
  });
  connect(even_, &QPushButton::clicked, this, [this] { arrange(core::GradientStopArrangement::even); });
  connect(reverse_, &QPushButton::clicked, this, [this] { arrange(core::GradientStopArrangement::reverse); });
  connect(double_, &QPushButton::clicked, this, [this] { arrange(core::GradientStopArrangement::double_cycle); });
  connect(delete_stop_, &QPushButton::clicked, this, [this] {
    if (callbacks_.delete_stop && !selected_stop_.text().empty()) callbacks_.delete_stop(selected_stop_);
  });
  wire_live(location_, [this](double value) {
    if (callbacks_.move_stop && !selected_stop_.text().empty())
      callbacks_.move_stop(selected_stop_, value / 100.0);
  });
  wire_live(midpoint_, [this](double value) {
    if (callbacks_.midpoint_stop && !selected_stop_.text().empty())
      callbacks_.midpoint_stop(selected_stop_, value / 100.0);
  });
  connect(stop_interpolation_, &QComboBox::activated, this, [this](int index) {
    if (!callbacks_.interpolate_stop || selected_stop_.text().empty()) return;
    if (!callbacks_.begin_gesture || !callbacks_.begin_gesture()) return;
    callbacks_.interpolate_stop(selected_stop_, gradient_stop_interpolation_at(stop_interpolation_, index));
    if (callbacks_.finish_gesture) callbacks_.finish_gesture();
  });
  wire_live(opacity_, [this](double value) {
    if (callbacks_.opacity_stop && !selected_stop_.text().empty())
      callbacks_.opacity_stop(selected_stop_, value / 100.0);
  });
  wire_live(sdf_distance_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.distance = value});
  });
  connect(data_channel_, &QComboBox::activated, this, [this](int index) {
    if (!callbacks_.material_changed) return;
    // Another channel has other units: refit the range in the same edit.
    const auto channel = static_cast<core::DataGradientChannel>(data_channel_->itemData(index).toInt());
    core::MaterialProperties properties{.data_channel = channel};
    if (const auto range = callbacks_.data_range ? callbacks_.data_range(channel) : std::nullopt) {
      properties.data_low = range->first; properties.data_high = range->second;
    }
    callbacks_.material_changed(properties);
  });
  wire_live(data_low_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.data_low = value});
  });
  wire_live(data_high_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.data_high = value});
  });
  connect(data_auto_, &QPushButton::clicked, this, [this] {
    const auto channel = static_cast<core::DataGradientChannel>(data_channel_->currentData().toInt());
    const auto range = callbacks_.data_range && data_channel_->currentIndex() >= 0 ? callbacks_.data_range(channel) : std::nullopt;
    if (range && callbacks_.material_changed) callbacks_.material_changed({.data_low = range->first, .data_high = range->second});
  });
  connect(index_reverse_,&QCheckBox::checkStateChanged,this,[this](Qt::CheckState state) {
    if(!refreshing_ && state!=Qt::PartiallyChecked && callbacks_.material_changed)
      callbacks_.material_changed({.index_reverse=state==Qt::Checked});
  });
  connect(sdf_pivot_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (!refreshing_ && callbacks_.material_changed) callbacks_.material_changed(
        {.sdf_pivot = static_cast<core::SdfPivotMode>(sdf_pivot_->itemData(index).toInt())});
  });
  connect(sdf_scale_mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (!refreshing_ && callbacks_.material_changed) callbacks_.material_changed(
        {.sdf_scale_mode = static_cast<core::SdfScaleMode>(
             sdf_scale_mode_->itemData(index).toInt())});
  });
  wire_live(sdf_offset_x_, [this](double value) {
    if (callbacks_.material_changed)
      callbacks_.material_changed({.sdf_offset_x = value});
  });
  wire_live(sdf_offset_y_, [this](double value) {
    if (callbacks_.material_changed)
      callbacks_.material_changed({.sdf_offset_y = value});
  });
  wire_live(sdf_pivot_x_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed(
        {.sdf_pivot_offset_x = value});
  });
  wire_live(sdf_pivot_y_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed(
        {.sdf_pivot_offset_y = value});
  });
  wire_live(sdf_rotation_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.sdf_rotation = value});
  });
  wire_live(sdf_scale_x_, [this](double value) {
    if (callbacks_.material_changed)
      callbacks_.material_changed({.sdf_scale_x = value});
  });
  wire_live(sdf_scale_y_, [this](double value) {
    if (callbacks_.material_changed)
      callbacks_.material_changed({.sdf_scale_y = value});
  });
  connect(pattern_mapping_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (!refreshing_ && index >= 0 && callbacks_.material_changed) callbacks_.material_changed(
        {.pattern_mapping = static_cast<core::PatternPaintMapping>(pattern_mapping_->itemData(index).toInt())});
  });
  wire_live(pattern_offset_x_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.pattern_offset_x = value});
  });
  wire_live(pattern_offset_y_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.pattern_offset_y = value});
  });
  wire_live(pattern_scale_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.pattern_scale = value});
  });
  wire_live(pattern_rotation_, [this](double value) {
    if (callbacks_.material_changed) callbacks_.material_changed({.pattern_rotation = value});
  });
}

QPushButton* FillSettingsControls::action_button(QString text, QString tooltip) {
  auto* button = new QPushButton(std::move(text), gradient_card_);
  button->setToolTip(std::move(tooltip)); button->setMinimumHeight(34); return button;
}

vecto::ui::ScrubbableDoubleSpinBox* FillSettingsControls::scrub_field(
    QWidget* parent, double low, double high, int decimals) {
  auto* field = new vecto::ui::ScrubbableDoubleSpinBox(parent);
  field->setRange(low, high); field->setDecimals(decimals); return field;
}

vecto::ui::ScrubbableDoubleSpinBox* FillSettingsControls::percentage_field(QString prefix) {
  auto* field = scrub_field(stop_details_, 0.0, 100.0, 2);
  field->setSuffix(QStringLiteral("%"));
  field->setPrefix(std::move(prefix) + QStringLiteral("  ")); return field;
}

void FillSettingsControls::arrange(core::GradientStopArrangement action) {
  if (callbacks_.arrange) callbacks_.arrange(action);
}

void FillSettingsControls::select_stop(const core::Uuid& id) {
  selected_stop_ = id; update_selected_details();
}

void FillSettingsControls::update_selected_details() {
  const auto selected = std::ranges::find(current_stops_, selected_stop_,
                                           &core::GradientStop::id);
  const bool available = selected != current_stops_.end();
  stop_details_->setVisible(available);
  if (!available) return;
  const auto index = static_cast<std::size_t>(selected - current_stops_.begin());
  stop_title_->setText(QStringLiteral("Stop %1").arg(index + 1U));
  stop_color_->setColor(selected->color); stop_color_->setEntryState(true, true);
  const QSignalBlocker opacity_block(opacity_),location_block(location_);
  opacity_->setValue(selected->color.alpha * 100.0);
  location_->setValue(selected->offset * 100.0);
  show_gradient_stop_shape(stop_interpolation_, midpoint_, current_stops_, selected_stop_);
  if (opacity_refresh_) opacity_refresh_();
  for (auto* key : animation_keys_) key->refresh();
}

void FillSettingsControls::configureMaterialAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed) {
  std::vector<std::pair<QWidget*,std::string>> fields;
  const auto binding=[&](std::string name) {
    return AuthoredControlBinding{.animatable=true,.addresses=[addresses,name]{return addresses(name);}};
  };
  struct Single {QWidget* input; QWidget** label; const char* name;};
  for(const auto& item:std::initializer_list<Single>{
      {type_,&type_label_,"type"},
      {data_channel_,&data_channel_label_,"data_channel"},
      {data_low_,&data_low_label_,"data_low"},{data_high_,&data_high_label_,"data_high"},
      {mapping_,&mapping_label_,"mapping_space"},
      {sdf_source_,&sdf_source_label_,"sdf_source"},
      {sdf_distance_,&sdf_distance_label_,"distance"},
      {sdf_rotation_,&sdf_rotation_label_,"sdf_rotation"},{sdf_pivot_,&sdf_pivot_label_,"sdf_pivot"},
      {sdf_scale_mode_,&sdf_scale_mode_label_,"sdf_scale_mode"},
      {pattern_mapping_,&pattern_mapping_label_,"pattern_mapping"},{pattern_scale_,&pattern_scale_label_,"pattern_scale"},
      {pattern_rotation_,&pattern_rotation_label_,"pattern_rotation"}}) {
    auto* form=item.input==mapping_ || item.input==type_ ? mapping_form_ : material_form_;
    material_controls_.formRow(editor,*form,item.input,binding(item.name),changed,failed);
    *item.label=nullptr; fields.emplace_back(item.input,item.name);
  }
  const auto [interpolation_index, caption] = AuthoredControlBindings::takeFormRow(*mapping_form_, interpolation_row_);
  interpolation_label_ = material_controls_.label(editor, interpolation_, caption,
      binding("interpolation"), changed, failed, this);
  mapping_form_->insertRow(interpolation_index, interpolation_label_, interpolation_row_);
  fields.emplace_back(interpolation_, "interpolation");
  if (auto* key = material_controls_.leading(editor, longest_hue_route_, binding("longest_hue_route"),
      changed, failed, interpolation_row_)) key->hide();
  fields.emplace_back(longest_hue_route_, "longest_hue_route");
  for(const auto& [input,name]:std::initializer_list<std::pair<QWidget*,const char*>>{
      {spread_,"extend"},{index_reverse_,"index_reverse"}}) {
    auto* key=material_controls_.leading(editor,input,binding(name),changed,failed,gradient_card_);
    if(key) key->hide();
    fields.emplace_back(input,name);
  }
  struct Pair {QWidget* row; QWidget** label; ui::ScrubbableDoubleSpinBox* x; ui::ScrubbableDoubleSpinBox* y; const char* name;};
  for(const auto& item:std::initializer_list<Pair>{
      {sdf_offset_row_,&sdf_offset_label_,sdf_offset_x_,sdf_offset_y_,"sdf_offset"},
      {sdf_pivot_offset_row_,&sdf_pivot_offset_label_,sdf_pivot_x_,sdf_pivot_y_,"sdf_pivot_offset"},
      {sdf_scale_row_,&sdf_scale_label_,sdf_scale_x_,sdf_scale_y_,"sdf_scale"},
      {pattern_offset_row_,&pattern_offset_label_,pattern_offset_x_,pattern_offset_y_,"pattern_offset"}}) {
    const auto [index,caption]=AuthoredControlBindings::takeFormRow(*material_form_,item.row);
    *item.label=nullptr; material_form_->insertRow(index,item.row);
    item.x->setFieldLabel(caption+QStringLiteral(" · X")); item.y->setFieldLabel(QStringLiteral("Y"));
    auto* layout=static_cast<QHBoxLayout*>(item.row->layout());
    for(auto* input:{item.x,item.y}) {
      const auto name=std::string(item.name)+(input==item.x ? ".x" : ".y");
      layout->removeWidget(input);
      layout->addWidget(material_controls_.row(editor,input,binding(name),changed,failed,item.row).widget,1);
      fields.emplace_back(input,name);
    }
  }
  material_refresh_=[this,&editor,addresses,fields] {
    for(const auto& [input,name]:fields) {
      const auto targets=addresses(name);
      if(auto* number=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(input))
        show_component_numeric_mixed(*number,editor.session.displayed_document(),targets);
      else if(input==sdf_source_ || input==longest_hue_route_ || qobject_cast<QComboBox*>(input) || qobject_cast<QCheckBox*>(input)) {
        std::optional<core::AnimationValue> first;
        bool mixed{};
        for(const auto& target:targets) if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
          if(first && *first!=*value) mixed=true;
          if(!first) first=value;
        }
        if(auto* combo=qobject_cast<QComboBox*>(input); combo && mixed) combo->setCurrentIndex(-1);
        if(input==longest_hue_route_ && mixed) show_gradient_hue_route(longest_hue_route_, std::nullopt);
        if(auto* checkbox=qobject_cast<QCheckBox*>(input)) {
          checkbox->setTristate(mixed);
          if(mixed) checkbox->setCheckState(Qt::PartiallyChecked);
        }
        if(input==sdf_source_) {
          sdf_source_->setMixed(mixed);
          sdf_source_->setClearWhenEmpty(mixed);
        }
      }
    }
    curvature_->refreshMixed();
    thickness_->refreshMixed();
    ramp_window_->refreshMixed();
    material_controls_.refresh();
  };
  curvature_->configureAnimation(editor, addresses, changed, failed);
  thickness_->configureAnimation(editor, addresses, changed, failed);
  ramp_window_->configureAnimation(editor, addresses, changed, failed);
}

}  // namespace vecto::ui::windows
