    auto* hdr_row = new QHBoxLayout;
    hdr_row->setSpacing(8);
    hdr_row->addWidget(new QLabel(QStringLiteral("RGB encoding"), this));
    encoding_ = new QComboBox(this);
    encoding_->setObjectName(QStringLiteral("ColorPickerEncoding"));
    encoding_->addItems({QStringLiteral("sRGB"), QStringLiteral("Scene-linear RGB")});
    encoding_->setMinimumWidth(150);
    encoding_->setAccessibleName(QStringLiteral("RGB encoding"));
    connect(encoding_, &QComboBox::currentIndexChanged, this, [this](int index) {
      rgb_encoding_ = core::profile_color_space(profile_, index == 1);
      refresh_controls();
    });
    apply_profile_encodings();
    hdr_row->addWidget(encoding_);
    exposure_ = new CompactScrubbableSpinBox(this);
    exposure_->setObjectName(QStringLiteral("ColorPickerExposure"));
    exposure_->setFieldLabel(QStringLiteral("Color exposure"));
    exposure_->setAccessibleName(QStringLiteral("Color exposure"));
    exposure_->setRange(-32.0, 32.0);
    exposure_->setDecimals(3);
    exposure_->setDefaultValue(0.0);
    exposure_->setSingleStep(.1);
    exposure_->setScrubStep(.1);
    exposure_->setScrubModifierSteps(.01, 1.0);
    exposure_->setSuffix(QStringLiteral(" stops"));
    exposure_->setMinimumWidth(240);
    const auto exposure_help = QStringLiteral(
        "Relative adjustment to each target's own scene-linear RGB: +1 stop doubles RGB; alpha is preserved. "
        "Range −32 to +32 stops; drag 0.1, Alt 0.01, Shift 1 stop per step. "
        "Zero/Reset to Default restores this gesture's start; Escape cancels the gesture. "
        "Accepted gestures return to zero. Reset Color uses the authored color default. "
        "Black stays black. Results beyond ±65504 linear RGB are rejected. "
        "Animation actions key Color, not exposure. View > Color Preview adjusts viewing exposure separately.");
    exposure_->setToolTip(exposure_help);
    exposure_->setAccessibleDescription(exposure_help);
    connect(exposure_, &QDoubleSpinBox::valueChanged, this, [this](double stops) {
      if (!refreshing_ && active_) preview_exposure(stops);
    });
    connect(exposure_, &QDoubleSpinBox::editingFinished, this, [this] { finish_exposure(); });
    exposure_->setEditingCanceledCallback([this] {
      if (exposure_active_) preview_exposure(0.0);
      finish_exposure();
    });
    hdr_row->addWidget(exposure_, 1);
    auto* reset_color = new QPushButton(QStringLiteral("Reset Color"), this);
    reset_color->setObjectName(QStringLiteral("ColorPickerReset"));
    reset_color->setAccessibleName(QStringLiteral("Reset Color to Default"));
    reset_color->setToolTip(QStringLiteral("Restore the authored color default through the current color edit, including normal animation and undo rules."));
    connect(reset_color, &QPushButton::clicked, this, [this] { apply_color(default_color_); });
    hdr_row->addWidget(reset_color);
    root->addLayout(hdr_row);
