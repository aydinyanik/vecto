#include "advanced_effect_organic_remap.inc"
void AdvancedEffectControls::setup_organic_flow(QVBoxLayout* root) {
  organic_flow_=new QWidget(this); organic_flow_->setObjectName("OrganicFlowEffectControls");
  auto* layout=new QVBoxLayout(organic_flow_); layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  auto* grid=new QGridLayout; grid->setContentsMargins(0,0,0,0); grid->setSpacing(5);
  grid->setColumnStretch(0,1); grid->setColumnStretch(1,1); layout->addLayout(grid);
  int index{};
  const auto add=[&](const char* name,const char* label,auto member,auto patch,
      double low,double high,double scale,const char* help) {
    const auto property=std::string("organic_flow.")+name;
    auto* control=settings_number(organic_flow_numbers_,&core::EffectEntry::organic_flow,
        &core::EffectProperties::organic_flow,property,label,member,patch,low,high,1,scale,1);
    if (scale==100) control->setSuffix("%");
    control->setToolTip(QString::fromUtf8(help));
    grid->addWidget(keyed(control,property),index/2,index%2); ++index;
  };
#define NUMBER(M,L,LO,HI,S,H) add(#M,L,&core::OrganicFlowSettings::M,&core::OrganicFlowPatch::M,LO,HI,S,H)
  NUMBER(pattern_scale,"Pattern Scale",1,256,1,"Reaction cell size in owner-local document units.");
  NUMBER(growth,"Growth",0,2,100,"Reaction growth that shapes the evolving flow. Supports Fields.");
  NUMBER(flow,"Flow",0,1000,1,"Maximum deformation in owner-local document units. Supports Fields.");
  NUMBER(speed,"Speed",0,4,100,"Simulation speed. At zero, deformation freezes; Restore still acts.");
  grid->addWidget(new AttributeGroupTitle("Source",organic_flow_),2,0,1,2); index=6;
  NUMBER(source_influence,"Source Influence",0,1,100,"How strongly the selected image channel shapes growth. Original image colors are preserved.");
  NUMBER(restore,"Restore",0,1,100,"Pulls stored deformation toward the original image. At 100%, resets it exactly. Use a Mask Field with Restore at 100%, or a Value Field from 0 to 100%.");
#undef NUMBER
  organic_channel_=new QComboBox(organic_flow_); organic_channel_->setObjectName("organic_flow.source_channel");
  organic_channel_->setAccessibleName("Source Channel");
  using C=core::ImageFieldChannel;
  for (const auto& [channel,label]:std::array{std::pair{C::luma,"Luma / Brightness"},
      std::pair{C::value,"Value"},std::pair{C::hue,"Hue"},std::pair{C::saturation,"Saturation"},
      std::pair{C::red,"Red"},std::pair{C::green,"Green"},std::pair{C::blue,"Blue"},std::pair{C::alpha,"Alpha"}})
    organic_channel_->addItem(QString::fromUtf8(label),int(channel));
  organic_channel_->setToolTip("Channel drives the simulation, not the output color. Hue uses a circular response with a seamless red boundary.");
  const auto channel=[this](C value) {
    core::EffectProperties p; p.organic_flow.emplace().source_channel=value; apply_once(p,"Set Organic Flow Channel");
  };
  bind_property_default(organic_channel_,core::OrganicFlowSettings{}.source_channel,channel);
  connect(organic_channel_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,channel](int i) {
    if (!refreshing_ && i>=0) channel(static_cast<C>(organic_channel_->itemData(i).toInt()));
  });
  grid->addWidget(new QLabel("Source Channel",organic_flow_),4,0);
  grid->addWidget(keyed(organic_channel_,"organic_flow.source_channel"),4,1);
  organic_invert_=new MixedStateCheckBox("Invert Source",organic_flow_);
  organic_invert_->setObjectName("organic_flow.source_invert");
  organic_invert_->setAccessibleName("Invert Source");
  const auto invert=[this](bool value) {
    core::EffectProperties p; p.organic_flow.emplace().source_invert=value; apply_once(p,"Invert Organic Flow Source");
  };
  bind_property_default(organic_invert_,false,invert);
  connect(organic_invert_,&QCheckBox::clicked,this,[this,invert](bool value) {if (!refreshing_) invert(value);});
  layout->addWidget(keyed(organic_invert_,"organic_flow.source_invert"));
  setup_organic_source_remap(layout);
  organic_noise_=new NoiseSettingsControl({[this] {return begin_gesture();},
      [this](const core::ScalarNoiseSettings&) {
        core::EffectProperties p; p.organic_flow_noise_settings=organic_noise_->changedProperties(); stream(p);
      },[this] {commit_gesture();},[this] {cancel_gesture();}},organic_flow_);
  organic_noise_->setObjectName("OrganicFlowNoiseSettings");
  const NoiseAnimationAddresses addresses=[this](std::string_view field) {
    std::vector<core::AnimationPropertyAddress> result;
    if (effect_ && effect_->type==core::EffectType::organic_flow)
      for (const auto& target:selected_(effect_->type)) result.push_back({target.definition,
          core::effect_animation_property(target.effect,"noise."+std::string(field))});
    return result;
  };
  layout->addWidget(new AttributeGroupTitle("Noise",organic_flow_));
  bind_noise_animation(*organic_noise_,editor_,addresses,changed_,failed_); layout->addWidget(organic_noise_);
  organic_noise_remap_=new CanonicalNoiseRemapControl(editor_,addresses,[this] {refresh_after_edit();},previewed_,failed_,organic_flow_);
  layout->addWidget(organic_noise_remap_); root->addWidget(organic_flow_);
}
void AdvancedEffectControls::refresh_organic_flow() {
  const bool visible=effect_ && effect_->type==core::EffectType::organic_flow;
  organic_flow_->setVisible(visible); if (!visible) return;
  for (const auto& number:organic_flow_numbers_) show_mixed(*number.control,number.read);
  const auto entries=selected_intents(); const auto& first=effect_->organic_flow;
  set_combo_mixed(*organic_channel_,std::ranges::any_of(entries,[&](const auto* e) {
    return e->organic_flow.source_channel!=first.source_channel;
  }),organic_channel_->findData(int(first.source_channel)));
  show_mixed(*organic_invert_,[](const auto& e) {return e.organic_flow.source_invert;});
  std::vector<core::ScalarNoiseSettings> settings;
  for (const auto* e:entries) settings.push_back(e->organic_flow.noise);
  organic_noise_->setSettings(first.noise); organic_noise_->setMixedSettings(settings); organic_noise_remap_->refresh();
  const auto& profile=first.source_remap;
  organic_source_remap_->setProfile(profile); auto count=profile.size(); bool endpoints{},mixed{};
  for (const auto* e:entries) {
    const auto& other=e->organic_flow.source_remap;
    count=std::min(count,other.size()); endpoints|=profile.size()!=other.size();
    mixed|=!std::ranges::equal(profile,other,[](const auto& a,const auto& b) {
      return a.position==b.position && a.value==b.value && a.in_handle==b.in_handle && a.out_handle==b.out_handle;
    });
  }
  organic_source_remap_->setCorrespondingPointCount(count,endpoints); organic_source_remap_->setProperty("vectoMixed",mixed);
  refresh_animation_keys();
}
