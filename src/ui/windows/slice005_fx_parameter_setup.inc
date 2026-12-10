    auto* effect_edit = effect_parameter_layout_ = new QGridLayout;
    effect_edit->setAlignment(Qt::AlignTop);
    effect_edit->setHorizontalSpacing(5); effect_edit->setVerticalSpacing(5);
    blur_radius_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
    blur_radius_->setRange(0.0, 10000.0); blur_radius_->setDecimals(2);
    blur_radius_->setSingleStep(1.0); blur_radius_->setDefaultValue(12.0);
    blur_radius_->setFieldLabel(QStringLiteral("Radius"));
    blur_radius_->setObjectName(QStringLiteral("EffectBlurRadiusField"));
    blur_radius_->setAccessibleName(QStringLiteral("Effect blur radius"));
    shadow_x_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
    shadow_y_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
    for (auto* field : {shadow_x_, shadow_y_}) {
      field->setRange(-100000.0, 100000.0); field->setDecimals(2);
      field->setSingleStep(1.0); field->setDefaultValue(8.0);
    }
    shadow_x_->setFieldLabel(QStringLiteral("Offset X"));
    shadow_y_->setFieldLabel(QStringLiteral("Offset Y"));
    shadow_x_->setObjectName(QStringLiteral("EffectShadowOffsetXField"));
    shadow_y_->setObjectName(QStringLiteral("EffectShadowOffsetYField"));
    shadow_x_->setAccessibleName(QStringLiteral("Drop Shadow horizontal offset"));
    shadow_y_->setAccessibleName(QStringLiteral("Drop Shadow vertical offset"));
    shadow_color_ = new ColorCard(QStringLiteral("Effect Color"),
        {[this] { return begin_shadow_color_edit(); },
         [this](core::Color color) { preview_shadow_color(color,true); },
         [this] { commit_shadow_color_edit(); },
         [this] { cancel_shadow_color_edit(); },
         [this] { open_shadow_picker(); }}, this);
    shadow_color_->setObjectName(QStringLiteral("EffectShadowColorCard"));
    set_shadow_color_default(core::EffectType::drop_shadow);
    shadow_color_->configureSwatchLink(editor_, [this] { return effect_key_addresses("shadow_color"); },
        [this] { changed_(); refresh(); }, failed_);
    inner_shadow_switch_ = new QPushButton(QStringLiteral("Switch to Highlight"), this);
    inner_shadow_switch_->setObjectName(QStringLiteral("EffectInnerShadowSwitch"));
    inner_shadow_switch_->setAccessibleName(QStringLiteral("Switch Inner Shadow between shadow and highlight"));
    bind_attribute_help(inner_shadow_switch_, QStringLiteral("effect.item.shadow_invert"));
    inner_shadow_switch_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    inner_shadow_switch_->hide();
    connect(inner_shadow_switch_, &QPushButton::clicked, this, [this] { switch_inner_shadow_tone(); });
    const auto keyed=[&](QWidget* field,std::string property) {
      auto* key=component_key(editor_,field->accessibleName(),[this,property]{return effect_key_addresses(property);},
          [this]{changed_(); refresh();},failed_,this,field);
      effect_keys_.push_back(key);
      return new ComponentKeyRow(field,key,this);
    };
    // Color leads; row 1 holds the light FX's Color Opacity while inspecting.
    // Blur radius is last, adjacent to the FX body's Spread or intensity rows.
    // The Inner Shadow switch sits beside the color card; the row follows the card's visibility.
    auto* color_pair = new QWidget(this);
    auto* pair_layout = new QHBoxLayout(color_pair);
    pair_layout->setContentsMargins(0, 0, 0, 0);
    pair_layout->setSpacing(5);
    pair_layout->addWidget(shadow_color_, 1);
    pair_layout->addWidget(inner_shadow_switch_);
    auto* color_key = component_key(editor_, shadow_color_->accessibleName(),
        [this] { return effect_key_addresses("shadow_color"); },
        [this] { changed_(); refresh(); }, failed_, this, shadow_color_);
    effect_keys_.push_back(color_key);
    effect_edit->addWidget(new ComponentKeyRow(color_pair, color_key, this, shadow_color_), 0, 0, 1, 2);
    effect_edit->addWidget(keyed(shadow_x_,"shadow_x"),2,0);
    effect_edit->addWidget(keyed(shadow_y_,"shadow_y"),2,1);
    // Radius with Spread to its right; the pair hides with Radius, and Spread
    // (placed once the FX controls exist) only shows for FX that also show Radius.
    radius_row_ = new QWidget(this);
    auto* radius_layout = new QHBoxLayout(radius_row_);
    radius_layout->setContentsMargins(0, 0, 0, 0);
    radius_layout->setSpacing(5);
    radius_layout->addWidget(keyed(blur_radius_,"blur_radius"), 1);
    effect_edit->addWidget(radius_row_,3,0,1,2);
    fx_settings_layout->addLayout(effect_edit);
    enabled_key_=component_key(editor_,QStringLiteral("Enabled"),[this] {
      return selected_effect() ? effect_key_addresses("enabled") : appearance_compositing_addresses("enabled");
    },
        [this]{changed_(); refresh();},failed_,this,enabled_);
    opacity_key_=component_key(editor_,QStringLiteral("Opacity"),[this] {
      return selected_effect() ? effect_key_addresses("shadow_opacity") : appearance_compositing_addresses("opacity");
    },[this]{changed_(); refresh();},failed_,this,opacity_);
    effect_keys_.push_back(component_key(editor_,QStringLiteral("Appearance Blend Mode"),
        [this]{return appearance_compositing_addresses("blend_mode");},
        [this]{changed_(); refresh();},failed_,this,appearance_blend_));
    overprint_key_=component_key(editor_,QStringLiteral("Overprint"),
        [this]{return appearance_compositing_addresses("overprint");},
        [this]{changed_(); refresh();},failed_,this,overprint_);
    overprint_row_=new ComponentKeyRow(overprint_,overprint_key_,this);
    layout->insertWidget(layout->indexOf(common_controls_)+1,overprint_row_);
    edit->insertWidget(0,enabled_key_,0,Qt::AlignVCenter);
    edit->insertWidget(2,opacity_key_,0,Qt::AlignVCenter);
    effect_keys_.push_back(enabled_key_); effect_keys_.push_back(opacity_key_);
    effect_keys_.push_back(overprint_key_);
