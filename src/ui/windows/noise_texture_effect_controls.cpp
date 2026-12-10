#include "noise_texture_effect_controls.hpp"
#include "pattern_membership.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {

NoiseTextureEffectControls::NoiseTextureEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), selected_(std::move(selected)),
      changed_(std::move(changed)), previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("NoiseTextureEffectControls");
  setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  colorize_ = new QCheckBox("Colorize",this); colorize_->setObjectName("EffectNoiseColorize");
  colorize_->setToolTip("Off: grayscale noise. On: use the color ramp. FX blend mode and opacity apply to both.");
  layout->addWidget(colorize_);
  bindings_.leading(editor_,colorize_,{.animatable=true,.addresses=[this] { return addresses("texture_colorize"); }},
      [this] { refresh(); changed_(); },failed_,this);
  bind_property_default(colorize_,false,[this](bool value) { apply({.texture_colorize=value}); });
  connect(colorize_,&QCheckBox::clicked,this,[this](bool value) { apply({.texture_colorize=value}); });
  colors_ = new QWidget(this); auto* colors_layout = new QVBoxLayout(colors_);
  colors_layout->setContentsMargins(0,0,0,0); colors_layout->setSpacing(5); layout->addWidget(colors_);
  ramp_ = new GradientRampControl({
    [this](const core::Uuid& id) { selected_stop_=id; refresh(); },
    [this](double offset, core::Color color) {
      auto next=stops_; const auto id=core::make_uuid_v7();
      core::GradientStop stop{id,offset,color};
      stop.interpolation=core::inserted_stop_interpolation(stops_,offset);
      next.push_back(stop);
      if (begin() && stream({.texture_stops=next})) { selected_stop_=id; commit(); }
    },
    [this] { return begin(); },
    [this](const core::Uuid& id,double value) { stream({.texture_stop=core::NoiseTextureStopProperties{.stop=id,.offset=value}}); },
    [this](const core::Uuid& id) {
      auto next=stops_; std::erase_if(next,[&](const auto& stop) { return stop.id==id; });
      stream({.texture_stops=next});
    },
    [this] { commit(); }, [this] { cancel(); },
    [this](const std::vector<core::GradientStop>& value) {
      return stream({.texture_stops=default_points_with_ids(value,stops_),.texture_stops_replace_values=true});
    },
    [this](const core::Uuid& id,double value) {
      stream({.texture_stop=core::NoiseTextureStopProperties{.stop=id,.midpoint=value}});
    }},colors_,core::default_gradient_stops({0,0,0,255}));
  ramp_->setObjectName("EffectNoiseRamp");
  gradient_tools_ = new EffectGradientTools(editor_,ramp_,{
      [this] { std::vector<core::EffectSelection> result; for (const auto& t:targets()) result.push_back(t.selection); return result; },
      [this] { return begin(); }, [this](const auto& edit) { return stream(edit); },
      [this] { commit(); }, [this] { cancel(); }, [this] { refresh(); changed_(); }, failed_,
      [this](const core::GradientStop& stop) {
        auto next=stops_; next.push_back(stop);
        if (!stream({.texture_stops=next})) return false;
        selected_stop_=stop.id;
        return true;
      }},colors_);
  colors_layout->addWidget(gradient_tools_);
  color_ = new CompactAppearanceColorControl("Gradient Stop",false,{
      [this] { return begin(); },
      [this](core::Color color) { stream({.texture_stop=core::NoiseTextureStopProperties{.stop=selected_stop_,.color=color}}); },
      [this] { commit(); }, [this] { cancel(); },{}},colors_,core::GradientStop{}.color);
  color_->setObjectName("EffectNoiseStopColor"); colors_layout->addWidget(color_);
  color_->configureAnimation(editor_,[this] { return stop_addresses("color"); },
      [this] { refresh(); changed_(); },failed_);
  color_->setSamplePreview([this](core::Color value) {
    if (!begin()) return;
    const auto found=std::ranges::find(stops_,selected_stop_,&core::GradientStop::id);
    if (found==stops_.end()) return;
    const auto index=std::size_t(found-stops_.begin());
    const auto entries=targets();
    if (std::ranges::any_of(entries,[&](const auto& t) { return t.settings.stops.size()!=stops_.size(); })) return;
    for (const auto& t:entries) {
      const auto& stop=t.settings.stops[index]; auto sample=value; sample.alpha=stop.color.alpha;
      if (!gesture_.check(editor_.effects.set_effect_properties({t.selection},
          {.texture_stop=core::NoiseTextureStopProperties{.stop=stop.id,.color=sample}}))) return;
    }
    refresh(); previewed_();
  });
  position_ = new ui::ScrubbableDoubleSpinBox(colors_);
  position_->setObjectName("EffectNoiseStopPosition"); position_->setFieldLabel("Position");
  position_->setAccessibleName("Gradient Stop Position"); position_->setRange(0,100);
  position_->setDecimals(2); position_->setSuffix("%"); position_->setDefaultValue(0);
  position_->setSingleStep(1); position_->setScrubStep(1); position_->setScrubModifierSteps(.1,10);
  colors_layout->addWidget(position_);
  bindings_.leading(editor_,position_,{.animatable=true,.addresses=[this] { return stop_addresses("offset"); }},
      [this] { refresh(); changed_(); },failed_,colors_);
  connect(position_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value) {
    if (!refreshing_) stream({.texture_stop=core::NoiseTextureStopProperties{.stop=selected_stop_,.offset=value/100}});
  });
  connect(position_,&QDoubleSpinBox::editingFinished,this,[this] { commit(); });
  position_->setEditingCanceledCallback([this] { cancel(); });
  auto* shape_row=new QHBoxLayout; shape_row->setContentsMargins(0,0,0,0); shape_row->setSpacing(5);
  interpolation_=gradient_stop_interpolation_combo(colors_);
  interpolation_->setObjectName("EffectNoiseStopInterpolation");
  midpoint_=gradient_stop_midpoint_field(colors_);
  midpoint_->setObjectName("EffectNoiseStopMidpoint");
  if (auto* key=bindings_.leading(editor_,interpolation_,{.animatable=true,
          .addresses=[this] { return stop_addresses("interpolation"); }},[this] { refresh(); changed_(); },failed_,colors_))
    shape_row->addWidget(key);
  shape_row->addWidget(interpolation_,1);
  if (auto* key=bindings_.leading(editor_,midpoint_,{.animatable=true,
          .addresses=[this] { return stop_addresses("midpoint"); }},[this] { refresh(); changed_(); },failed_,colors_))
    shape_row->addWidget(key);
  shape_row->addWidget(midpoint_,1);
  colors_layout->addLayout(shape_row);
  connect(interpolation_,&QComboBox::activated,this,[this](int index) {
    apply({.texture_stop=core::NoiseTextureStopProperties{.stop=selected_stop_,
        .interpolation=gradient_stop_interpolation_at(interpolation_,index)}});
  });
  connect(midpoint_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value) {
    if (!refreshing_ && begin())
      stream({.texture_stop=core::NoiseTextureStopProperties{.stop=selected_stop_,.midpoint=value/100}});
  });
  connect(midpoint_,&QDoubleSpinBox::editingFinished,this,[this] { commit(); });
  midpoint_->setEditingCanceledCallback([this] { cancel(); });
  noise_ = new NoiseSettingsControl({[this] { return begin(); },
      [this](const core::ScalarNoiseSettings&) { stream({.texture_noise_settings=noise_->changedProperties()}); },
      [this] { commit(); }, [this] { cancel(); }},this);
  noise_->setObjectName("EffectNoiseSettings"); layout->addWidget(noise_);
  const NoiseAnimationAddresses noise_addresses=[this](std::string_view field) {
    return addresses("noise."+std::string(field));
  };
  bind_noise_animation(*noise_,editor_,noise_addresses,[this] { refresh(); changed_(); },failed_);
  remap_=new CanonicalNoiseRemapControl(editor_,noise_addresses,
      [this] { refresh(); changed_(); },previewed_,failed_,this);
  layout->addWidget(remap_); hide();
}

NoiseTextureEffectControls::~NoiseTextureEffectControls() {
  gradient_tools_->cancelSampling();
  color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool NoiseTextureEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void NoiseTextureEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  const bool rays=effect && effect->type==core::EffectType::light_rays;
  const auto next_type = effect && core::uses_effect_color_ramp(effect->type) ? effect->type : core::EffectType::noise;
  if (next_type!=type_) ramp_->setDefaultValue(next_type==core::EffectType::gradient_map ||
      next_type==core::EffectType::stroke ? core::default_gradient_map_stops()
      : next_type==core::EffectType::lenia ? core::default_lenia_stops()
      : core::default_gradient_stops(rays?core::Color{255,100,24,255}:core::Color{0,0,0,255}));
  type_=next_type;
  const bool noise = type_ == core::EffectType::noise;
  colorize_->setVisible(noise);noise_->setVisible(noise);remap_->setVisible(noise);
  // A Stroke shows its ramp only with the Gradient fill.
  const bool stroke_ramp = !effect || effect->type != core::EffectType::stroke ||
      effect->stroke.fill == core::StrokeFxFill::gradient;
  const auto next = effect && core::uses_effect_color_ramp(effect->type) && stroke_ramp &&
      (!rays || effect->light_color_mode == core::LightColorMode::ramp) ? effect->id : core::Uuid{};
  if (next!=current_) { gradient_tools_->cancelSampling(); color_->cancelEditing(); selected_stop_={}; }
  current_=next; setVisible(!current_.text().empty()); refresh();
}

auto NoiseTextureEffectControls::targets() const -> std::vector<Target> {
  std::vector<Target> result;
  if (current_.text().empty()) return result;
  for (const auto& selection : gesture_ ? gesture_.effects() : selected_(type_)) {
    if (std::ranges::any_of(result,[&](const auto& t) { return t.selection==selection; })) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    if (!entries) continue;
    const auto found=std::ranges::find(*entries,selection.effect,&core::EffectEntry::id);
    if (found!=entries->end() && found->type==type_) result.push_back({selection,found->noise_texture});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> NoiseTextureEffectControls::addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition,
      core::effect_animation_property(t.selection.effect,field)});
  return result;
}

std::vector<core::AnimationPropertyAddress> NoiseTextureEffectControls::stop_addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto selected=std::ranges::find(stops_,selected_stop_,&core::GradientStop::id);
  if (selected==stops_.end()) return result;
  const auto index=std::size_t(selected-stops_.begin());
  for (const auto& t : targets()) {
    if (t.settings.stops.size()!=stops_.size()) return {};
    result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,
        core::noise_texture_stop_field(t.settings.stops[index].id,field))});
  }
  return result;
}

bool NoiseTextureEffectControls::begin() { return gesture_.begin_effects(label(), [this] { return targets(); }); }

const char* NoiseTextureEffectControls::label() const {
  if (type_ == core::EffectType::gradient_map) return "Edit Gradient Map";
  if (type_ == core::EffectType::stroke) return "Edit Stroke Gradient";
  if (type_ == core::EffectType::light_rays) return "Edit Light Rays Ramp";
  if (type_ == core::EffectType::lenia) return "Edit Lenia Color Map";
  return "Edit Noise";
}

bool NoiseTextureEffectControls::stream(const core::EffectProperties& edit) {
  if (refreshing_ || !begin() || !gesture_.submit_effects(edit, label())) return false;
  refresh(); previewed_(); return true;
}

void NoiseTextureEffectControls::apply(const core::EffectProperties& edit) { if (stream(edit)) commit(); }

void NoiseTextureEffectControls::commit() { gesture_.commit(); }

void NoiseTextureEffectControls::cancel() { gesture_.cancel(); }

void NoiseTextureEffectControls::refresh() {
  const auto values=targets(); if (values.empty()) return;
  refreshing_=true;
  const auto& first=values.front().settings;
  gradient_tools_->refresh();
  const bool mixed=std::ranges::any_of(values,[&](const auto& t) { return t.settings.colorize!=first.colorize; });
  { const QSignalBlocker blocker(colorize_); colorize_->setTristate(mixed);
    colorize_->setCheckState(mixed ? Qt::PartiallyChecked : first.colorize ? Qt::Checked : Qt::Unchecked); }
  colorize_->setProperty("vectoMixed",mixed);
  colors_->setVisible(type_ != core::EffectType::noise || (first.colorize && !mixed));
  const bool compatible=std::ranges::all_of(values,[&](const auto& t) { return t.settings.stops.size()==first.stops.size(); });
  colors_->setEnabled(compatible);
  colors_->setToolTip(compatible ? "" : "Select filters with matching stop counts to edit their ramps together.");
  stops_=first.stops; ramp_->setStops(stops_,selected_stop_); selected_stop_=ramp_->selectedStop();
  bool ramp_mixed=!compatible;
  for (const auto& target : values) if (compatible)
    for (std::size_t i=0;i<stops_.size();++i)
      ramp_mixed |= stops_[i].offset!=target.settings.stops[i].offset || stops_[i].color!=target.settings.stops[i].color ||
          stops_[i].interpolation!=target.settings.stops[i].interpolation ||
          stops_[i].midpoint!=target.settings.stops[i].midpoint;
  ramp_->setProperty("vectoMixed",ramp_mixed);
  const auto stop=std::ranges::find(stops_,selected_stop_,&core::GradientStop::id);
  if (stop!=stops_.end()) {
    color_->setColor(stop->color);
    bool position_mixed{};
    const auto index=std::size_t(stop-stops_.begin());
    if (compatible) for (const auto& target : values) position_mixed |= stop->offset!=target.settings.stops[index].offset;
    if (!position_->hasFocus() || !gesture_) set_numeric_mixed(*position_,position_mixed,stop->offset*100);
    bool shape_mixed{};
    if (compatible) for (const auto& target : values)
      shape_mixed |= stop->interpolation!=target.settings.stops[index].interpolation ||
          stop->midpoint!=target.settings.stops[index].midpoint;
    if (!midpoint_->hasFocus() || !gesture_)
      show_gradient_stop_shape(interpolation_,midpoint_,stops_,selected_stop_,shape_mixed);
  }
  if (!gesture_) {
    std::vector<core::ScalarNoiseSettings> settings;
    for (const auto& t : values) settings.push_back(t.settings.noise);
    noise_->setMixedSettings(settings);
  }
  // Seamless acts only on FX of objects inside a Pattern.
  const auto& document = editor_.session.displayed_document();
  noise_->setSeamlessAvailable(type_ == core::EffectType::noise && std::ranges::any_of(values, [&](const auto& t) {
    return appearance_owner_wraps(document, t.selection.definition);
  }));
  remap_->refresh(); bindings_.refresh(); refreshing_=false;
}

}  // namespace vecto::ui::windows
