void AdvancedEffectControls::setup_datamosh(QVBoxLayout* root) {
  datamosh_=new QWidget(this);
  datamosh_->setObjectName(QStringLiteral("DatamoshEffectControls"));
  auto* column=new QVBoxLayout(datamosh_);
  column->setContentsMargins(0,0,0,0); column->setSpacing(5);
  // Temporal Damage is the shared FX page title; drift and color/randomness fold below it.
  QGridLayout* layout{}; int index{};
  const auto grid=[&](QGridLayout* next) {
    layout=next; index=0;
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
    layout->setColumnStretch(0,1); layout->setColumnStretch(1,1);
  };
  const auto fold=[&](const char* title) {
    auto* section=new CollapsibleAttributeSection(QString::fromUtf8(title),[&](QWidget* parent) {
      auto* body=new QWidget(parent); grid(new QGridLayout(body)); return body;
    },datamosh_);
    section->setDefaultExpanded(false); column->addWidget(section);
  };
  grid(new QGridLayout); column->addLayout(layout);
  const auto add=[&](const char* name,const char* label,auto member,auto patch,
      double low,double high,double step,double scale,int decimals,const char* help,const char* suffix=nullptr) {
    const auto property=std::string("datamosh.")+name;
    auto* control=settings_number(datamosh_numbers_,&core::EffectEntry::datamosh,
        &core::EffectProperties::datamosh,property,label,member,patch,low,high,step,scale,decimals);
    if (scale==100) control->setSuffix(QStringLiteral("%"));
    if (suffix) control->setSuffix(QString::fromUtf8(suffix));
    control->setToolTip(QString::fromUtf8(help));
    layout->addWidget(keyed(control,property),index/2,index%2); ++index;
  };
#define NUMBER(MEMBER,LABEL,LOW,HIGH,STEP,SCALE,DECIMALS,HELP) add(#MEMBER,LABEL,&core::DatamoshSettings::MEMBER,&core::DatamoshPatch::MEMBER,LOW,HIGH,STEP,SCALE,DECIMALS,HELP)
#define UNIT_NUMBER(MEMBER,LABEL,LOW,HIGH,STEP,SCALE,DECIMALS,SUFFIX,HELP) add(#MEMBER,LABEL,&core::DatamoshSettings::MEMBER,&core::DatamoshPatch::MEMBER,LOW,HIGH,STEP,SCALE,DECIMALS,HELP,SUFFIX)
  NUMBER(block_size,"Block Size",4,128,1,1,1,"Stable world-space block grid used to estimate source motion.");
  NUMBER(motion_strength,"Motion Strength",0,4,1,100,1,"Carries corrupted color with estimated source motion. Fields control motion strength.");
  NUMBER(persistence,"Persistence",0,1,1,100,1,"How much corrupted color survives each frame. At 100%, history does not fade automatically.");
  NUMBER(refresh_amount,"Refresh Amount",0,1,1,100,1,"Replaces corrupted color with fresh pixels. A moving Field refreshes the history itself.");
  NUMBER(corruption,"Corruption",0,1,1,100,1,"Suppresses fresh color updates in seeded blocks. Zero restores fresh input; transparency is always preserved.");
  NUMBER(mixed_blocks,"Mixed Blocks",0,1,1,100,1,"Splits detailed or poorly matched blocks into smaller ones, like codec macroblocks. Flat still areas keep large blocks.");
  fold("Drift");
  UNIT_NUMBER(gravity_speed,"Gravity Speed",0,2000,1,1,1," u/s","Drifts retained color every frame, in document units per second. Zero keeps still sources still. Fields control the speed.");
  UNIT_NUMBER(gravity_direction,"Gravity Direction",-3600,3600,1,1,1,"°","Drift direction; 0° points right and 90° points down. Fields can steer the direction across the image.");
  UNIT_NUMBER(gravity_variation,"Gravity Variation",0,1,1,100,1,nullptr,"Gives each block its own seeded drift speed, so some blocks fall faster than others.");
  fold("Color / Randomness");
  NUMBER(channel_split,"RGB Split",0,1,1,100,1,"Moves red further and blue less than green along the trail, separating colored fringes. Fields control the split.");
  UNIT_NUMBER(hue_shift,"Trail Hue Shift",-3600,3600,1,1,1,"°/s","Rotates retained trail hue each second, so older trails drift further around the color wheel. Fields control the rate.");
  UNIT_NUMBER(saturation_decay,"Saturation Decay",0,1,1,100,1,nullptr,"Fades retained trail color toward gray each second. Fields control the decay.");
  UNIT_NUMBER(quantization,"Trail Quantization",0,1,1,100,1,nullptr,"Posterizes and pixelates retained trail color; longer-lived trails become crunchier. Fields control the amount.");
  NUMBER(seed,"Seed",0,1000000,1,1,0,"Stable block corruption pattern; independent of playback order.");
#undef UNIT_NUMBER
#undef NUMBER
  root->addWidget(datamosh_);
}

void AdvancedEffectControls::refresh_datamosh() {
  const bool visible=effect_ && effect_->type==core::EffectType::datamosh;
  datamosh_->setVisible(visible); if (!visible) return;
  for (const auto& number:datamosh_numbers_) show_mixed(*number.control,number.read);
  refresh_animation_keys();
}
