#include "path_length_gradient_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

PathLengthGradientControls::PathLengthGradientControls(Callbacks callbacks, QWidget* parent)
  : QWidget(parent), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("StrokeGradientControls"));
  setAccessibleName(QStringLiteral("Stroke gradient editor"));
  auto* root = new QVBoxLayout(this); root->setContentsMargins(0, 0, 0, 0); root->setSpacing(7);
  spread_ = new QComboBox(this);
  spread_->addItem(QStringLiteral("Pad"), static_cast<int>(core::GradientExtendMode::pad));
  spread_->addItem(QStringLiteral("Reflect"), static_cast<int>(core::GradientExtendMode::reflect));
  spread_->addItem(QStringLiteral("Repeat"), static_cast<int>(core::GradientExtendMode::repeat));
  spread_->setAccessibleName(QStringLiteral("Stroke gradient spread mode"));
  bind_combo_default(spread_, spread_->findData(static_cast<int>(core::FillMaterialIntent{}.extend)));
  auto* spread_form = new QFormLayout;
  material_form_=spread_form;
  auto* direction_row = new QHBoxLayout; direction_row->setSpacing(8);
  auto* spread_label = new QLabel(QStringLiteral("Spread"), this);
  spread_label->setMinimumWidth(80);
  direction_row->addWidget(spread_label);
  direction_row->addWidget(spread_, 1);
  reverse_=new MixedStateCheckBox(QStringLiteral("Reverse Direction"),this);
  reverse_->setObjectName(QStringLiteral("StrokeGradientReverse"));
  reverse_->setAccessibleName(QStringLiteral("Reverse gradient direction"));
  initialize_property(reverse_,false);
  direction_row->addWidget(reverse_);
  ramp_window_ = new GradientRampWindowControls({callbacks_.parameters, callbacks_.begin_gesture,
      callbacks_.finish_gesture, callbacks_.cancel_gesture}, QStringLiteral("StrokeGradient"), this);
  direction_row->addWidget(ramp_window_->spacingButton());
  spread_form->addRow(direction_row);
  spread_form->addRow(ramp_window_);
  interpolation_ = gradient_interpolation_combo(this);
  interpolation_->setObjectName(QStringLiteral("StrokeGradientInterpolation"));
  bind_combo_default(interpolation_, interpolation_->findData(
      static_cast<int>(core::PathLengthMaterialIntent{}.interpolation)));
  auto* interpolation_row = new QHBoxLayout; interpolation_row->setSpacing(8);
  auto* interpolation_label = new QLabel(QStringLiteral("Interpolation"), this);
  interpolation_label->setMinimumWidth(80);
  interpolation_row->addWidget(interpolation_label);
  interpolation_row->addWidget(interpolation_, 1);
  longest_hue_route_ = gradient_hue_route_button(this);
  longest_hue_route_->setObjectName(QStringLiteral("StrokeGradientLongestHueRoute"));
  interpolation_row->addWidget(longest_hue_route_);
  spread_form->addRow(interpolation_row);
  root->addLayout(spread_form);
  mapping_row_=new QWidget(this);
  auto* mapping_layout=new QHBoxLayout(mapping_row_); mapping_layout->setContentsMargins(0,0,0,0); mapping_layout->setSpacing(8);
  auto* mapping_label=new QLabel(QStringLiteral("Mapping"),mapping_row_); mapping_label->setMinimumWidth(80);
  mapping_=new QComboBox(mapping_row_); mapping_->setObjectName(QStringLiteral("StrokeGradientMappingSpace"));
  mapping_->setAccessibleName(QStringLiteral("Stroke gradient mapping space"));
  mapping_->addItem(QStringLiteral("Object Bounds"),static_cast<int>(core::MappingSpace::object_bounds));
  mapping_->addItem(QStringLiteral("Canvas"),static_cast<int>(core::MappingSpace::world));
  bind_combo_default(mapping_,0);
  mapping_layout->addWidget(mapping_label); mapping_layout->addWidget(mapping_,1);
  spread_form->addRow(mapping_row_);
  connect(mapping_,&QComboBox::activated,this,[this](int index) {
    if(callbacks_.parameters) callbacks_.parameters({.mapping_space=static_cast<core::MappingSpace>(mapping_->itemData(index).toInt())});
  });
  connect(reverse_,&QCheckBox::checkStateChanged,this,[this](Qt::CheckState state) {
    if(!refreshing_ && state!=Qt::PartiallyChecked && callbacks_.reverse) callbacks_.reverse(state==Qt::Checked);
  });
  connect(interpolation_, &QComboBox::activated, this, [this](int index) {
    if (callbacks_.parameters) callbacks_.parameters(
        {.interpolation = static_cast<core::BlendColorSpace>(interpolation_->itemData(index).toInt())});
  });
  connect(longest_hue_route_, &QToolButton::clicked, this, [this](bool checked) {
    if (callbacks_.parameters) callbacks_.parameters({.longest_hue_route = checked});
  });
  connect(spread_, &QComboBox::activated, this, [this](int index) {
    if (callbacks_.spread) callbacks_.spread(
        static_cast<core::GradientExtendMode>(spread_->itemData(index).toInt()));
  });
  auto* actions = new QHBoxLayout;
  for (const auto& item : std::initializer_list<std::pair<QString, core::GradientStopArrangement>>{
           {QStringLiteral("Even"), core::GradientStopArrangement::even},
           {QStringLiteral("Reverse"), core::GradientStopArrangement::reverse},
           {QStringLiteral("Double"), core::GradientStopArrangement::double_cycle}}) {
    auto* button = new QPushButton(item.first, this); button->setMinimumHeight(30);
    connect(button, &QPushButton::clicked, this, [this, action = item.second] {
      if (callbacks_.arrange) callbacks_.arrange(action);
    });
    actions->addWidget(button);
    if (item.second == core::GradientStopArrangement::double_cycle) double_ = button;
  }
  root->addLayout(actions);
  actions_ = actions;

  ramp_ = new GradientRampControl({
      [this](const core::Uuid& id) { select_stop(id); },
      [this](double offset, core::Color color) {
        if (callbacks_.add_stop) callbacks_.add_stop(offset, color);
      },
      [this] { return callbacks_.begin_gesture && callbacks_.begin_gesture(); },
      [this](const core::Uuid& id, double offset) {
        if (callbacks_.move_stop) callbacks_.move_stop(id, offset);
      },
      [this](const core::Uuid& id) {
        if (stops_.size() > 2U) {
          if (callbacks_.delete_stop) callbacks_.delete_stop(id);
        } else if (callbacks_.cancel_gesture) callbacks_.cancel_gesture();
      },
      [this] { if (callbacks_.finish_gesture) callbacks_.finish_gesture(); },
      [this] { if (callbacks_.cancel_gesture) callbacks_.cancel_gesture(); },
      callbacks_.gradient_value,
      [this](const core::Uuid& id, double midpoint) {
        if (callbacks_.set_stop_midpoint) callbacks_.set_stop_midpoint(id, midpoint);
      }}, this,
      {{{}, 0.0, core::AppearanceEntry{}.color}, {{}, 1.0, {255, 255, 255, 255}}});
  sampling_ = new GradientSamplingControls(ramp_, {callbacks_.sample, callbacks_.cleanup,
      callbacks_.begin_gesture, callbacks_.finish_gesture, callbacks_.cancel_gesture}, this);
  root->addWidget(sampling_);

  details_ = new QFrame(this);
  auto* details = new QVBoxLayout(details_); details->setContentsMargins(0, 2, 0, 0);
  color_ = new CompactAppearanceColorControl(QStringLiteral("Gradient Key"), false,
      {[this] { return callbacks_.begin_gesture && callbacks_.begin_gesture(); },
       [this](core::Color color) {
         if (callbacks_.set_stop_color && !selected_.text().empty())
           callbacks_.set_stop_color(selected_, color);
       },
       [this] { if (callbacks_.finish_gesture) callbacks_.finish_gesture(); },
       [this] { if (callbacks_.cancel_gesture) callbacks_.cancel_gesture(); }, {}}, details_);
  color_->setDefaultValue(core::GradientStop{}.color);
  color_row_=new QHBoxLayout; color_row_->addWidget(color_); details->addLayout(color_row_);
  values_row_=new QHBoxLayout;
  auto* row = values_row_;
  position_ = new vecto::ui::ScrubbableDoubleSpinBox(details_);
  position_->setObjectName(QStringLiteral("StrokeGradientStopLocation"));
  position_->setRange(0.0, 100.0); position_->setDecimals(2);
  position_->setSuffix(QStringLiteral("%")); position_->setFieldLabel(QStringLiteral("Location"));
  opacity_ = new vecto::ui::ScrubbableDoubleSpinBox(details_);
  opacity_->setObjectName(QStringLiteral("StrokeGradientStopOpacity"));
  opacity_->setRange(0.0, 100.0); opacity_->setDecimals(2);
  opacity_->setDefaultValue(100.0);
  opacity_->setSuffix(QStringLiteral("%")); opacity_->setFieldLabel(QStringLiteral("Opacity"));
  remove_ = new QPushButton(details_);
  set_icon_button(remove_, u"trash-2", QStringLiteral("Delete selected gradient key"),
                  {16, 16});
  remove_->setFixedSize(30, 30);
  row->addWidget(opacity_, 1); row->addWidget(position_, 1);
  row->addWidget(remove_); details->addLayout(row);
  shape_row_ = new QHBoxLayout;
  interpolation_stop_ = gradient_stop_interpolation_combo(details_);
  interpolation_stop_->setObjectName(QStringLiteral("StrokeGradientStopInterpolation"));
  midpoint_ = gradient_stop_midpoint_field(details_);
  midpoint_->setObjectName(QStringLiteral("StrokeGradientStopMidpoint"));
  shape_row_->addWidget(interpolation_stop_, 1);
  shape_row_->addWidget(midpoint_, 1);
  details->addLayout(shape_row_);
  root->addWidget(details_);
  noise_area_=new QWidget(this); noise_area_->setObjectName(QStringLiteral("StrokeNoiseControls"));
  auto* noise_layout=new QVBoxLayout(noise_area_); noise_layout->setContentsMargins(0,0,0,0);
  root->addWidget(noise_area_);
  warning_ = new QLabel(this); warning_->setWordWrap(true);
  warning_->setStyleSheet(QStringLiteral("color:#F0B45A")); root->addWidget(warning_);

  wire_live(position_, [this](double value) {
    if (callbacks_.move_stop && !selected_.text().empty())
      callbacks_.move_stop(selected_, value / 100.0);
  });
  wire_live(midpoint_, [this](double value) {
    if (callbacks_.set_stop_midpoint && !selected_.text().empty())
      callbacks_.set_stop_midpoint(selected_, value / 100.0);
  });
  connect(interpolation_stop_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || !callbacks_.set_stop_interpolation || selected_.text().empty()) return;
    if (!callbacks_.begin_gesture || !callbacks_.begin_gesture()) return;
    callbacks_.set_stop_interpolation(selected_, gradient_stop_interpolation_at(interpolation_stop_, index));
    if (callbacks_.finish_gesture) callbacks_.finish_gesture();
  });
  wire_live(opacity_, [this](double value) {
    if (callbacks_.set_stop_opacity && !selected_.text().empty())
      callbacks_.set_stop_opacity(selected_, value / 100.0);
  });
  connect(remove_, &QPushButton::clicked, this, [this] {
    if (callbacks_.delete_stop && !selected_.text().empty()) callbacks_.delete_stop(selected_);
  });
}

void PathLengthGradientControls::configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider fields,
    StopAddresses addresses, std::function<void()> changed, std::function<void(QString)> failed) {
  link_ = bind_gradient_swatch_link(editor, *ramp_, *actions_, std::move(fields),
      [addresses](const core::Uuid& stop) { return addresses(stop, "color"); }, std::move(changed), std::move(failed));
}

void PathLengthGradientControls::configureAnimation(core::EditorServices& editor,StopAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed) {
  color_->configureExposure(editor, [this, addresses] { return addresses(selected_, "color"); },
      changed, failed);
  const auto add=[&](QBoxLayout* row,int index,QString label,std::string field,ui::ScrubbableDoubleSpinBox* numeric=nullptr) {
    auto* key=component_key(editor,label,[this,addresses,field]{return addresses(selected_,field);},changed,failed,details_,numeric ? static_cast<QWidget*>(numeric) : color_);
    row->insertWidget(index,key,0,Qt::AlignVCenter); animation_keys_.push_back(key);
  };
  add(color_row_,0,QStringLiteral("Stroke Stop Color"),"color");
  const auto alpha=core::color_component_animation_property("color",core::ColorAnimationComponent::alpha);
  add(values_row_,0,QStringLiteral("Stroke Stop Opacity"),alpha,opacity_);
  add(values_row_,2,QStringLiteral("Stroke Stop Location"),"offset",position_);
  add(shape_row_,1,QStringLiteral("Stroke Stop Midpoint"),"midpoint",midpoint_);
  auto* interpolation_key=component_key(editor,QStringLiteral("Stroke Stop Interpolation"),
      [this,addresses]{return addresses(selected_,"interpolation");},changed,failed,details_,interpolation_stop_);
  shape_row_->insertWidget(0,interpolation_key,0,Qt::AlignVCenter);
  animation_keys_.push_back(interpolation_key);
  opacity_refresh_=[this,&editor,addresses,alpha] {
    show_component_numeric_mixed(*opacity_,editor.session.displayed_document(),addresses(selected_,alpha),100.0);
  };
}

void PathLengthGradientControls::configureNoiseAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed,std::function<void()> preview) {
  noise_values_=[&editor,addresses] {
    std::vector<core::ScalarNoiseSettings> result;
    for(const auto& address:addresses("frequency")) {
      auto field=std::string_view(address.property);
      if(const auto* noise=core::material_noise_animation_target(editor.session.displayed_document(),address.owner,field)) result.push_back(*noise);
    }
    return result;
  };
  bind_noise_=[this,&editor,addresses,changed,failed,preview] {
    noise_remap_=new CanonicalNoiseRemapControl(editor,addresses,changed,preview,failed,noise_area_);
    static_cast<QVBoxLayout*>(noise_area_->layout())->addWidget(noise_remap_);
    bind_noise_animation(*noise_settings_,editor,addresses,changed,failed);
  };
  if(noise_settings_) bind_noise_();
}

// The noise editor and its remap are built with the first Noise mode.
void PathLengthGradientControls::ensure_noise_settings() {
  if(noise_settings_) return;
  noise_settings_=new NoiseSettingsControl({callbacks_.begin_gesture,
    [this](const core::ScalarNoiseSettings&) {
      if(callbacks_.parameters) callbacks_.parameters({.noise_settings=noise_settings_->changedProperties()});
    },callbacks_.finish_gesture,callbacks_.cancel_gesture},noise_area_);
  noise_settings_->findChild<QWidget*>("NoiseSeed")->setObjectName("StrokeNoiseSeed");
  noise_settings_->findChild<QWidget*>("NoiseScale")->setObjectName("StrokeNoiseScale");
  static_cast<QVBoxLayout*>(noise_area_->layout())->addWidget(noise_settings_);
  if(bind_noise_) bind_noise_();
}

void PathLengthGradientControls::configureMaterialAnimation(core::EditorServices& editor,MaterialAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed) {
  for(const auto& [input,name]:std::initializer_list<std::pair<QWidget*,const char*>>{
      {spread_,"extend"},{interpolation_,"interpolation"},{longest_hue_route_,"longest_hue_route"},
      {reverse_,"reverse"},{mapping_,"mapping_space"}}) {
    auto* key=material_controls_.leading(editor,input,
        {.animatable=true,.addresses=[addresses,name]{return addresses(name);}},changed,failed,this);
    if(key) key->hide();
  }
  ramp_window_->configureAnimation(editor,addresses,changed,failed);
  material_refresh_=[this,&editor,addresses] {
    ramp_window_->refreshMixed();
    std::optional<core::AnimationValue> first; bool mixed{};
    for(const auto& target:addresses("extend"))
      if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
        if(first && *first!=*value) mixed=true;
        if(!first) first=value;
      }
    if(mixed) spread_->setCurrentIndex(-1);
    first.reset(); mixed=false;
    for(const auto& target:addresses("interpolation"))
      if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
        if(first && *first!=*value) mixed=true;
        if(!first) first=value;
      }
    if(mixed) interpolation_->setCurrentIndex(-1);
    first.reset(); mixed=false;
    for(const auto& target:addresses("longest_hue_route"))
      if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
        if(first && *first!=*value) mixed=true;
        if(!first) first=value;
      }
    show_gradient_hue_route(longest_hue_route_, mixed || !first ? std::nullopt : std::optional{std::get<bool>(*first)});
    first.reset(); mixed=false;
    for(const auto& target:addresses("reverse"))
      if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
        if(first && *first!=*value) mixed=true;
        if(!first) first=value;
      }
    reverse_->setTristate(mixed);
    if(mixed) reverse_->setCheckState(Qt::PartiallyChecked);
    else if(first) reverse_->setChecked(std::get<bool>(*first));
    first.reset(); mixed=false;
    for(const auto& target:addresses("mapping_space"))
      if(const auto value=core::animation_base_value(editor.session.displayed_document(),target.owner,target.property)) {
        if(first && *first!=*value) mixed=true;
        if(!first) first=value;
      }
    if(mixed) mapping_->setCurrentIndex(-1);
    material_controls_.refresh();
  };
}

void PathLengthGradientControls::setEntry(const core::AppearanceEntry* entry, bool eligible) {
  refreshing_ = true; eligible_ = eligible; stops_.clear(); warning_->clear();
  if (link_) link_->refresh();
  const bool active = entry && entry->path_length_material;
  if (active && entry->path_length_material->kind == core::PathLengthMaterialKind::unknown) {
    warning_->setText(QStringLiteral("Unsupported material is preserved and disabled."));
  } else if (active) {
    stops_ = entry->path_length_material->stops;
    spread_->setCurrentIndex(spread_->findData(
        static_cast<int>(entry->path_length_material->extend)));
    interpolation_->setCurrentIndex(interpolation_->findData(
        static_cast<int>(entry->path_length_material->interpolation)));
    show_gradient_hue_route(longest_hue_route_, entry->path_length_material->longest_hue_route);
    ramp_->setInterpolation(entry->path_length_material->interpolation, entry->path_length_material->longest_hue_route);
  } else if (entry && !eligible) {
    warning_->setText(QStringLiteral("Gradients require vector stroke geometry."));
  }
  ramp_->setStops(stops_, selected_.text().empty() ? std::nullopt
                                                  : std::optional<core::Uuid>{selected_});
  selected_ = ramp_->selectedStop(); update_details();
  const bool enabled = active && eligible_;
  sampling_->setEntry(entry, true, enabled);
  spread_->setEnabled(enabled);
  interpolation_->setEnabled(enabled);
  longest_hue_route_->setEnabled(enabled);
  reverse_->setTristate(false);
  reverse_->setChecked(active && entry->path_length_material->reverse);
  reverse_->setEnabled(enabled);
  const bool index=active && entry->path_length_material->mode==core::PathGradientMode::index;
  const bool noise=active && entry->path_length_material->mode==core::PathGradientMode::noise;
  mapping_row_->setVisible(active && !index && !noise && entry->path_length_material->mode!=core::PathGradientMode::along_curve);
  mapping_->setEnabled(enabled);
  mapping_->setCurrentIndex(active ? mapping_->findData(static_cast<int>(entry->path_length_material->mapping_space)) : 0);
  noise_area_->setVisible(noise); noise_area_->setEnabled(enabled);
  if(noise) {
    ensure_noise_settings();
    auto values=noise_values_ ? noise_values_() : std::vector<core::ScalarNoiseSettings>{};
    if(values.empty()) values.push_back(entry->path_length_material->noise);
    noise_settings_->setMixedSettings(values);
    if(noise_remap_) noise_remap_->refresh();
  }
  ramp_window_->setVisible(active && !noise);
  ramp_window_->spacingButton()->setVisible(index);
  ramp_window_->setControlsEnabled(enabled);
  ramp_window_->setWindow(active ? core::gradient_ramp_window(*entry->path_length_material) : core::GradientRampWindow{},
      active ? entry->path_length_material->index_spacing : core::IndexGradientSpacing::ends);
  double_->setEnabled(enabled && stops_.size() >= 2U && stops_.size() * 2U <= 256U);
  if(material_refresh_) material_refresh_();
  refreshing_ = false;
}

void PathLengthGradientControls::select_stop(const core::Uuid& id) { selected_ = id; update_details(); }

void PathLengthGradientControls::update_details() {
  const auto found = std::ranges::find(stops_, selected_, &core::GradientStop::id);
  const bool available = found != stops_.end(); details_->setVisible(available);
  if (!available) return;
  color_->setColor(found->color); color_->setEntryState(true, true);
  const QSignalBlocker opacity_block(opacity_),position_block(position_);
  opacity_->setValue(found->color.alpha * 100.0);
  position_->setValue(found->offset * 100.0);
  show_gradient_stop_shape(interpolation_stop_, midpoint_, stops_, selected_);
  if (opacity_refresh_) opacity_refresh_();
  for (auto* key : animation_keys_) key->refresh();
  remove_->setEnabled(eligible_ && stops_.size() > 2U);
}

}  // namespace vecto::ui::windows
