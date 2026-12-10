auto* fx_menu = new QMenu(add_fx_);
populate_effect_menu(fx_menu, [this](core::EffectType type) { add_effect(type); },
    QStringLiteral("Appearance"), QStringLiteral("Appearance"),
    effect_menu_preview(editor_, [this](core::EffectType type) { return add_or_preview_effect(type, true); },
                        [this] { previewed_(); }));
add_fx_->setMenu(fx_menu);
add_fx_->setToolTip(QStringLiteral("Select an FX group or one of its effects to add inside it. Select a Style row to add outside groups."));
