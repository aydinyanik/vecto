void AdvancedEffectControls::setup_light_effect(QVBoxLayout* root) {
  light_effect_=new QWidget(this);
  auto* layout=new QVBoxLayout(light_effect_);
  layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  const auto number=[&](const char* label,const char* name,const char* property,
      double core::EffectEntry::*intent,std::optional<double> core::EffectProperties::*edit,
      double low,double high,double initial,double scale,double step=1) {
    auto* control=field(label,name,low,high,initial,step);
    auto* row=keyed(control,property);
    light_numbers_.push_back({{control,row,intent,edit,scale},property});layout->addWidget(row);
  };
  number("Intensity (%)","EffectLightIntensity","light_intensity",&core::EffectEntry::light_intensity,&core::EffectProperties::light_intensity,0,10000,100,100);
  number("Threshold","EffectLightThreshold","light_threshold",&core::EffectEntry::light_threshold,&core::EffectProperties::light_threshold,0,1000,.8,1,.01);
  number("Soft Knee (%)","EffectLightKnee","light_knee",&core::EffectEntry::light_knee,&core::EffectProperties::light_knee,0,100,50,100);
  number("Saturation (%)","EffectLightSaturation","light_saturation",&core::EffectEntry::light_saturation,&core::EffectProperties::light_saturation,0,200,100,100);
  number("Halo Balance (%)","EffectBloomBalance","bloom_balance",&core::EffectEntry::bloom_balance,&core::EffectProperties::bloom_balance,0,100,50,100);
  number("Warmth (%)","EffectHalationWarmth","halation_warmth",&core::EffectEntry::halation_warmth,&core::EffectProperties::halation_warmth,0,100,75,100);
  number("Highlight Protection (%)","EffectHalationProtection","halation_protection",&core::EffectEntry::halation_protection,&core::EffectProperties::halation_protection,0,100,100,100);
  light_color_mode_=new QComboBox(light_effect_);
  number("Angle (°)","EffectStreaksAngle","streaks_angle",&core::EffectEntry::streaks_angle,&core::EffectProperties::streaks_angle,-36000,36000,45,1);
  number("Fade (%)","EffectStreaksFade","streaks_fade",&core::EffectEntry::streaks_fade,&core::EffectProperties::streaks_fade,0,100,50,100);
  number("Dispersion (%)","EffectStreaksDispersion","streaks_dispersion",&core::EffectEntry::streaks_dispersion,&core::EffectProperties::streaks_dispersion,0,100,0,100);
  number("Spacing","EffectStreaksSpacing","streaks_spacing",&core::EffectEntry::streaks_spacing,&core::EffectProperties::streaks_spacing,1,10000,40,1);
  number("Width (%)","EffectStreaksWidth","streaks_width",&core::EffectEntry::streaks_width,&core::EffectProperties::streaks_width,.1,25,10,100);
  streaks_count_=field("Count","EffectStreaksCount",1,128,4,1,0);
  streaks_count_row_=keyed(streaks_count_,"streaks_count");layout->addWidget(streaks_count_row_);
#include "advanced_effect_rays_setup.inc"
  light_color_mode_->setObjectName("EffectLightColorMode");
  light_color_mode_->setAccessibleName("Glow color mode");
  light_color_mode_->addItems({QStringLiteral("Source"),QStringLiteral("Tint"),QStringLiteral("Solid")});
  initialize_property(light_color_mode_,0);
  bind_property_reset(light_color_mode_,[this] {
    core::EffectProperties p;p.light_color_mode=effect_ && (effect_->type==core::EffectType::exponential_glow || effect_->type==core::EffectType::halation || effect_->type==core::EffectType::light_rays) ? core::LightColorMode::solid : core::LightColorMode::source;
    apply_once(p,"Reset Glow Color Mode");refresh_after_edit();
  });
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Color"),light_effect_));
  layout->addWidget(keyed(light_color_mode_,"light_color_mode",QStringLiteral("Color")));
  connect(light_color_mode_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index) {
    if(refreshing_ || index<0) return;
    core::EffectProperties p;p.light_color_mode=static_cast<core::LightColorMode>(index);
    apply_once(p,"Set Glow Color Mode");refresh_after_edit();
  });
  setup_glow_colors(layout);
  root->addWidget(light_effect_);
}

void AdvancedEffectControls::refresh_light_effect() {
  const bool active=effect_ && core::is_radiance_effect(effect_->type) && effect_->type!=core::EffectType::spectral_refraction;
  light_effect_->setVisible(active);if(!active) return;
  refresh_glow_colors();
  refresh_light_rays();
  if(effect_->type==core::EffectType::light_rays && light_color_mode_->count()==3) light_color_mode_->addItem("Ramp");
  else if(effect_->type!=core::EffectType::light_rays && light_color_mode_->count()==4) light_color_mode_->removeItem(3);
  streaks_count_row_->setVisible(effect_->type==core::EffectType::streaks);
  streaks_count_->setValue(effect_->streaks_count);
  show_mixed(*streaks_count_,[](const auto& e) {return e.streaks_count;});
  light_color_mode_->setItemText(2,effect_->type==core::EffectType::exponential_glow ? QStringLiteral("Two Colors") : QStringLiteral("Solid"));
  for(const auto& entry:light_numbers_) {
    entry.row->setVisible(core::light_property_supported(effect_->type,entry.property) || core::projected_property_supported(effect_->type,entry.property));
    entry.control->setValue(((*effect_).*entry.intent)*entry.scale);
    show_mixed(*entry.control,[&](const auto& e) {return e.*entry.intent;},entry.scale);
  }
  const auto entries=selected_intents();
  const bool mixed=std::ranges::any_of(entries,[&](const auto* e) {return e->light_color_mode!=effect_->light_color_mode;});
  light_color_mode_->setPlaceholderText(QString(QChar(0x2014)));
  light_color_mode_->setCurrentIndex(mixed?-1:int(effect_->light_color_mode));
  light_color_mode_->setProperty("vectoMixed",mixed);
}
