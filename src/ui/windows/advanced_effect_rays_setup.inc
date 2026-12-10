  number("Origin X","EffectRaysOriginX","projected_light_x",&core::EffectEntry::projected_light_x,&core::EffectProperties::projected_light_x,-100000,100000,0,1);
  number("Origin Y","EffectRaysOriginY","projected_light_y",&core::EffectEntry::projected_light_y,&core::EffectProperties::projected_light_y,-100000,100000,0,1);
  number("Direction (°)","EffectRaysDirection","projected_rotation",&core::EffectEntry::projected_rotation,&core::EffectProperties::projected_rotation,-360000,360000,0,1);
  number("Cone (°)","EffectRaysCone","rays_cone",&core::EffectEntry::rays_cone,&core::EffectProperties::rays_cone,0,360,90,1);
  number("Reach","EffectRaysReach","projected_length",&core::EffectEntry::projected_length,&core::EffectProperties::projected_length,0,10000,400,1);
  number("Distance Fade (%)","EffectRaysFade","projected_fade",&core::EffectEntry::projected_fade,&core::EffectProperties::projected_fade,0,100,100,100);
  number("Spread (°)","EffectRaysSpread","projected_spread_angle",&core::EffectEntry::projected_spread_angle,&core::EffectProperties::projected_spread_angle,0,90,2,1,.1);
  number("Density","EffectRaysDensity","rays_density",&core::EffectEntry::rays_density,&core::EffectProperties::rays_density,1,1000,40,1);
  number("Sharpness (%)","EffectRaysSharpness","rays_sharpness",&core::EffectEntry::rays_sharpness,&core::EffectProperties::rays_sharpness,0,100,50,100);
  number("Variation (%)","EffectRaysVariation","rays_variation",&core::EffectEntry::rays_variation,&core::EffectProperties::rays_variation,0,100,75,100);
  number("Evolution","EffectRaysEvolution","rays_evolution",&core::EffectEntry::rays_evolution,&core::EffectProperties::rays_evolution,-1000000,1000000,0,1,.01);
  number("Core Size","EffectRaysCoreSize","rays_core_size",&core::EffectEntry::rays_core_size,&core::EffectProperties::rays_core_size,0,10000,12,1);
  number("Core Intensity (%)","EffectRaysCoreIntensity","rays_core_intensity",&core::EffectEntry::rays_core_intensity,&core::EffectProperties::rays_core_intensity,0,10000,100,100);
  const auto mode=[&](const char* name,const char* property,const char* label,QStringList choices,
      std::optional<bool> core::EffectProperties::*member,bool invert) {
    auto* control=new QComboBox(light_effect_);control->setObjectName(name);control->addItems(choices);
    initialize_property(control,0);bind_property_reset(control,[this,member,invert] {
      core::EffectProperties p;p.*member=invert;apply_once(p,"Reset Light Rays Mode");refresh_after_edit();
    });
    auto* row=keyed(control,property,QString::fromUtf8(label));layout->addWidget(row);
    connect(control,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,member,invert](int index) {
      if(refreshing_ || index<0) return;core::EffectProperties p;p.*member=(index!=0)!=invert;
      apply_once(p,"Set Light Rays Mode");refresh_after_edit();
    });return std::pair{control,row};
  };
  std::tie(rays_projection_,rays_projection_row_)=mode("EffectRaysProjection","projected_perspective","Projection",{"Point","Parallel"},&core::EffectProperties::projected_perspective,true);
  std::tie(rays_ramp_direction_,rays_ramp_direction_row_)=mode("EffectRaysRampDirection","rays_ramp_along","Ramp Direction",{"Across Fan","Along Length"},&core::EffectProperties::rays_ramp_along,false);
  rays_occluder_row_=new QWidget(light_effect_);auto* occlusion=new QHBoxLayout(rays_occluder_row_);
  occlusion->setContentsMargins(0,0,0,0);rays_occluders_=new QComboBox(rays_occluder_row_);
  rays_occluders_->setObjectName("EffectRaysOccluders");occlusion->addWidget(rays_occluders_,1);
  auto* add=new QPushButton("Add Occluder",rays_occluder_row_);add->setObjectName("EffectRaysAddOccluder");occlusion->addWidget(add);layout->addWidget(rays_occluder_row_);
  connect(add,&QPushButton::clicked,this,[this] {
    commit_gesture();const auto result=editor_.effects.add_light_ray_occluders(selected_(core::EffectType::light_rays));
    if(!result.ok) failed_(QString::fromStdString(result.message));else changed_();
  });
  connect(rays_occluders_,qOverload<int>(&QComboBox::activated),this,[this](int index) {
    const auto data=rays_occluders_->itemData(index).toStringList();if(data.size()!=2) return;
    commit_gesture();const auto result=editor_.session.select_effect(core::EffectSelection{core::Uuid{data[0].toStdString()},core::Uuid{data[1].toStdString()}});
    if(result.ok) changed_();else failed_(QString::fromStdString(result.message));
  });
