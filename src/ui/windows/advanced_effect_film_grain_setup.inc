film_grain_ = new QWidget(this);
auto* grain_layout = new QGridLayout(film_grain_);
grain_layout->setContentsMargins(0, 0, 0, 0);
grain_amount_ = field("Amount", "EffectFilmGrainAmount", 0.0, 100.0, 25.0, 1.0);
grain_size_ = field("Size", "EffectFilmGrainSize", 0.25, 32.0, 1.5, 0.25);
grain_roughness_ = field("Roughness", "EffectFilmGrainRoughness",
                         0.0, 100.0, 50.0, 1.0);
grain_softness_ = field("Softness", "EffectFilmGrainSoftness",
                        0.0, 100.0, 10.0, 1.0);
grain_monochromatic_ = new MixedStateCheckBox(
    QStringLiteral("Monochromatic"), film_grain_);
grain_monochromatic_->setObjectName(QStringLiteral("EffectFilmGrainMonochromatic"));
grain_mapping_ = new QComboBox(film_grain_);
grain_mapping_->setObjectName(QStringLiteral("EffectFilmGrainMapping"));
grain_mapping_->setAccessibleName(QStringLiteral("Film grain mapping"));
grain_mapping_->addItems({QStringLiteral("Object"), QStringLiteral("Canvas")});
grain_seamless_ = new MixedStateCheckBox(QStringLiteral("Seamless"), film_grain_);
grain_seamless_->setObjectName(QStringLiteral("EffectFilmGrainSeamless"));
grain_seamless_->setAccessibleName(QStringLiteral("Repeat the grain seamlessly with the Pattern tile"));
grain_color_amount_ = field("Color Amount", "EffectFilmGrainColorAmount",
                             0.0, 100.0, 30.0, 1.0);
grain_shadows_ = field("Shadows", "EffectFilmGrainShadows",
                       0.0, 100.0, 75.0, 1.0);
grain_midtones_ = field("Midtones", "EffectFilmGrainMidtones",
                        0.0, 100.0, 100.0, 1.0);
grain_highlights_ = field("Highlights", "EffectFilmGrainHighlights",
                          0.0, 100.0, 65.0, 1.0);
grain_seed_ = field("Seed", "EffectFilmGrainSeed", 0.0, 2147483647.0,
                    0.0, 1.0, 0);
grain_evolution_ = field("Evolution", "EffectFilmGrainEvolution",
                         0.0, 1000.0, 0.0, 1.0);
grain_randomize_ = new QPushButton(QStringLiteral("Randomize Seed"), film_grain_);
grain_randomize_->setObjectName(QStringLiteral("EffectFilmGrainRandomize"));
grain_randomize_->setAccessibleName(QStringLiteral("Randomize film grain seed"));
grain_layout->addWidget(keyed(grain_amount_,"film_grain_amount"), 0, 0);
grain_layout->addWidget(keyed(grain_size_,"film_grain_size"), 0, 1);
grain_layout->addWidget(keyed(grain_roughness_,"film_grain_roughness"), 1, 0);
grain_layout->addWidget(keyed(grain_softness_,"film_grain_softness"), 1, 1);
grain_layout->addWidget(keyed(grain_monochromatic_,"film_grain_monochromatic"), 2, 0);
grain_layout->addWidget(keyed(grain_mapping_,"film_grain_mapping",QStringLiteral("Mapping")), 2, 1);
// Shown only inside a Pattern (refresh_grain_seamless).
grain_seamless_row_ = keyed(grain_seamless_,"film_grain_seamless");
grain_seamless_row_->hide();
grain_layout->addWidget(grain_seamless_row_, 3, 0, 1, 2);
grain_layout->addWidget(keyed(grain_color_amount_,"film_grain_color_amount"), 4, 0, 1, 2);
grain_layout->addWidget(new AttributeGroupTitle(QStringLiteral("Tonal Response"), film_grain_), 5, 0, 1, 2);
grain_layout->addWidget(keyed(grain_shadows_,"film_grain_shadows"), 6, 0);
grain_layout->addWidget(keyed(grain_midtones_,"film_grain_midtones"), 6, 1);
grain_layout->addWidget(keyed(grain_highlights_,"film_grain_highlights"), 7, 0);
grain_layout->addWidget(new AttributeGroupTitle(QStringLiteral("Evolution"), film_grain_), 8, 0, 1, 2);
grain_layout->addWidget(keyed(grain_seed_,"film_grain_seed"), 9, 0);
grain_layout->addWidget(grain_randomize_, 9, 1);
grain_layout->addWidget(keyed(grain_evolution_,"film_grain_evolution"), 10, 0, 1, 2);
root->addWidget(film_grain_);
