noise_deform_ = new QWidget(this);
auto* noise_deform_layout = new QVBoxLayout(noise_deform_);
noise_deform_layout->setContentsMargins(0, 0, 0, 0);
auto* noise_deform_amounts = new QWidget(noise_deform_);
auto* noise_deform_amounts_layout = new QGridLayout(noise_deform_amounts);
noise_deform_amounts_layout->setContentsMargins(0, 0, 0, 0);
noise_deform_amount_x_ = field("Amount X", "EffectNoiseDeformAmountXField",
                             -10000.0, 10000.0, 12.0, 1.0);
noise_deform_amount_y_ = field("Amount Y", "EffectNoiseDeformAmountYField",
                             -10000.0, 10000.0, 12.0, 1.0);
noise_deform_amount_x_->setToolTip(QStringLiteral(
    "Maximum horizontal displacement in owner-local document units"));
noise_deform_amount_y_->setToolTip(QStringLiteral(
    "Maximum vertical displacement in owner-local document units"));
noise_deform_amounts_layout->addWidget(keyed(noise_deform_amount_x_,"noise_deform_amount_x"), 0, 0);
noise_deform_amounts_layout->addWidget(keyed(noise_deform_amount_y_,"noise_deform_amount_y"), 0, 1);
noise_deform_layout->addWidget(noise_deform_amounts);
noise_deform_layout->addWidget(new AttributeGroupTitle(QStringLiteral("Noise"), noise_deform_));
noise_deform_noise_ = new NoiseSettingsControl({
    [this] { return begin_gesture(); },
    [this](const core::ScalarNoiseSettings&) {
      core::EffectProperties properties;
      properties.noise_deform_settings = noise_deform_noise_->changedProperties();
      stream(properties);
    },
    [this] { commit_gesture(); },
    [this] { cancel_gesture(); }}, noise_deform_);
noise_deform_noise_->setObjectName(QStringLiteral("EffectNoiseDeformSettings"));
const NoiseAnimationAddresses noise_remap_addresses=[this](std::string_view field) {
  std::vector<core::AnimationPropertyAddress> result;
  if(effect_ && effect_->type==core::EffectType::noise_deform)
    for(const auto& target:selected_(effect_->type)) result.push_back({target.definition,
      core::effect_animation_property(target.effect,"noise."+std::string(field))});
  return result;
};
bind_noise_animation(*noise_deform_noise_,editor_,noise_remap_addresses,changed_,failed_);
noise_deform_layout->addWidget(noise_deform_noise_);
noise_deform_remap_=new CanonicalNoiseRemapControl(editor_,noise_remap_addresses,
    [this]{refresh_after_edit();},previewed_,failed_,noise_deform_);
noise_deform_layout->addWidget(noise_deform_remap_);
root->addWidget(noise_deform_);
