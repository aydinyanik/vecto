void AdvancedEffectControls::setup_ink_bleed(QVBoxLayout* root) {
  ink_bleed_=new QWidget(this);
  ink_bleed_->setObjectName(QStringLiteral("InkBleedEffectControls"));
  auto* column=new QVBoxLayout(ink_bleed_);
  column->setContentsMargins(0,0,0,0); column->setSpacing(5);
  // Each group pairs its numbers two per row; Bleed is the shared FX page title.
  QGridLayout* layout{}; int index{};
  const auto grid=[&](QGridLayout* next) {
    layout=next; index=0;
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
    layout->setColumnStretch(0,1); layout->setColumnStretch(1,1);
  };
  const auto fold=[&](const char* title) {
    auto* section=new CollapsibleAttributeSection(QString::fromUtf8(title),[&](QWidget* parent) {
      auto* body=new QWidget(parent); grid(new QGridLayout(body)); return body;
    },ink_bleed_);
    section->setDefaultExpanded(false); column->addWidget(section);
  };
  grid(new QGridLayout); column->addLayout(layout);
  const auto add=[&](const char* name,const char* label,auto member,auto patch,
      double low,double high,double step,double scale,int decimals,const char* suffix,const char* help) {
    const auto property=std::string("ink_bleed.")+name;
    auto* control=settings_number(ink_bleed_numbers_,&core::EffectEntry::ink_bleed,
        &core::EffectProperties::ink_bleed,property,label,member,patch,low,high,step,scale,decimals);
    if (scale==100) control->setSuffix(QStringLiteral("%"));
    if (suffix) control->setSuffix(QString::fromUtf8(suffix));
    control->setToolTip(QString::fromUtf8(help));
    layout->addWidget(keyed(control,property),index/2,index%2); ++index;
  };
#define NUMBER(MEMBER,LABEL,LOW,HIGH,STEP,SCALE,DECIMALS,SUFFIX,HELP) add(#MEMBER,LABEL,&core::InkBleedSettings::MEMBER,&core::InkBleedPatch::MEMBER,LOW,HIGH,STEP,SCALE,DECIMALS,SUFFIX,HELP)
  NUMBER(spread,"Spread",0,1000,1,1,1," u/s","How fast the ink front travels, in document units per second. It slows as it nears Reach. Fields control the speed.");
  NUMBER(reach,"Reach",0,1000,1,1,1," u","Furthest distance ink travels from the source, in document units. Fields control the reach.");
  NUMBER(density,"Density",0,1,1,100,1,nullptr,"Ink strength right at the source. Lower it so text stays readable against its own stain.");
  NUMBER(dilution,"Dilution",0,1,1,100,1,nullptr,"How much ink strength is lost by Reach; at 100% the ink fades out completely. Fields control the dilution.");
  NUMBER(decay,"Decay",0,20,.1,1,2,nullptr,"Exponential falloff of the dilution. 0 fades linearly; higher values thin the ink quickly near the source, then level off.");
  NUMBER(feathering,"Feathering",0,1,1,100,1,nullptr,"Streaks that run outward from each edge point, distorting the dilution and the outer edge like ink wicking into paper.");
  NUMBER(blend,"Blend",0,100,.5,1,1," u","Width over which ink fronts that meet mix into each other, in document units. Zero keeps a sharp meeting line.");
  column->addWidget(new AttributeGroupTitle(QStringLiteral("Paper / Flow"),ink_bleed_));
  grid(new QGridLayout); column->addLayout(layout);
  NUMBER(paper_scale,"Paper Scale",.5,256,.5,1,1," u","Size of the paper fibers that make the ink front ragged, in document units.");
  NUMBER(paper_grain,"Paper Grain",0,1,1,100,1,nullptr,"How strongly the paper texture speeds up and slows down the ink front.");
  NUMBER(flow,"Flow",0,1,1,100,1,nullptr,"Bends the ink along a swirling flow so paths, contours and streaks meander instead of running straight out.");
  NUMBER(flow_scale,"Flow Scale",1,512,1,1,1," u","Size of the swirls that Flow follows, in document units.");
  NUMBER(diffusion,"Diffusion",0,1,1,100,1,nullptr,"Mixes neighbouring colors while the ink is still wet (about one second after it arrives).");
  fold("Edge / Color");
  NUMBER(edge_darkening,"Edge Darkening",0,1,1,100,1,nullptr,"Pools pigment at the wet front, giving the dark rim of a dried ink stain.");
  NUMBER(edge_width,"Edge Width",.5,100,.5,1,1," u","Thickness of the dark rim, in document units. The rim fades smoothly toward the inside.");
  NUMBER(hue_shift,"Hue Shift",-3600,3600,1,1,1,"°","Rotates the ink hue the further it travels, reaching this angle at Reach. Gray and black ink stay neutral.");
  fold("Direction / Randomness");
  NUMBER(gravity,"Gravity",0,1,1,100,1,nullptr,"Pulls the ink toward Gravity Direction, so it runs further downhill like a drip.");
  NUMBER(gravity_direction,"Gravity Direction",-3600,3600,1,1,1,"°","Direction the ink runs; 0° points right and 90° points down.");
  NUMBER(seed,"Seed",0,1000000,1,1,0,nullptr,"Stable paper texture pattern.");
#undef NUMBER
  root->addWidget(ink_bleed_);
}

void AdvancedEffectControls::refresh_ink_bleed() {
  const bool visible=effect_ && effect_->type==core::EffectType::ink_bleed;
  ink_bleed_->setVisible(visible); if (!visible) return;
  for (const auto& number:ink_bleed_numbers_) show_mixed(*number.control,number.read);
  refresh_animation_keys();
}
