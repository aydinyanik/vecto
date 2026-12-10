    auto* rgba_footer = new QHBoxLayout; rgba_footer->setSpacing(7);
    rgba_footer->addWidget(new QLabel(QStringLiteral("RGBA"), this));
    auto* rgba_group = new QFrame(this); rgba_group->setObjectName(QStringLiteral("rgbaFieldGroup"));
    rgba_group->setStyleSheet(QStringLiteral(
        "#rgbaFieldGroup{background:transparent;border:0;}"
        "#rgbaFieldGroup QDoubleSpinBox{padding:0;"
        "border:1px solid #34352F;border-radius:0;border-left:0;}"
        "#rgbaFieldGroup QDoubleSpinBox[rgbaEdge='first']{border-left:1px solid #34352F;"
        "border-top-left-radius:6px;border-bottom-left-radius:6px;"
        "border-top-right-radius:0;border-bottom-right-radius:0;}"
        "#rgbaFieldGroup QDoubleSpinBox[rgbaEdge='last']{border-top-left-radius:0;"
        "border-bottom-left-radius:0;border-top-right-radius:6px;border-bottom-right-radius:6px;}"
        "#rgbaFieldGroup QDoubleSpinBox[invalidInput='true']{border:1px solid #D95A55;}"
        "#rgbaFieldGroup QLineEdit{background:transparent;border:0;border-radius:0;padding:0 3px;}"
        "#rgbaFieldGroup QPushButton{background:transparent;border:0;padding:5px;}"));
    auto* rgba_layout = new QHBoxLayout(rgba_group);
    rgba_layout->setContentsMargins(0, 0, 0, 0); rgba_layout->setSpacing(0);
    constexpr std::array<const char*, 4> rgba_names{"Red", "Green", "Blue", "Alpha"};
    constexpr std::array<const char*, 4> rgba_prefixes{"R", "G", "B", "A"};
    for (std::size_t channel = 0; channel < rgba_.size(); ++channel) {
      auto* value = new CompactScrubbableSpinBox(rgba_group);
      value->setPrefix(QString::fromLatin1(rgba_prefixes[channel]) + QStringLiteral(" "));
      value->setProperty("rgbaEdge", channel == 0 ? "first" : channel == 3 ? "last" : "middle");
      value->setFixedWidth(110);
      value->setAccessibleName(QString::fromLatin1(rgba_names[channel]));
      value->setEditingCanceledCallback([this] { cancel_explicit_edit(); });
      connect(value, &QDoubleSpinBox::valueChanged, this, [this, channel](double component) {
        if (refreshing_) return;
        if (channel == 3) apply_alpha(component / (rgba_normalized_ ? 1.0 : 255.0));
        else apply_rgb_component(channel, component);
      });
      rgba_[channel] = value; rgba_layout->addWidget(value);
    }
    rgba_footer->addWidget(rgba_group);
    auto* mode_group = new QFrame(this); mode_group->setObjectName(QStringLiteral("rgbaModeGroup"));
    auto* mode_layout = new QHBoxLayout(mode_group);
    mode_layout->setContentsMargins(0, 0, 0, 0); mode_layout->setSpacing(0);
    constexpr std::array<const char*, 2> mode_labels{"×255", "×1"};
    for (std::size_t index = 0; index < rgba_mode_buttons_.size(); ++index) {
      auto* mode = new QToolButton(mode_group);
      mode->setCheckable(true); mode->setAutoExclusive(true); mode->setFixedSize(52, 30);
      mode->setProperty("modeEdge", index == 0 ? "first" : "last");
      mode->setText(QString::fromUtf8(mode_labels[index]));
      mode->setObjectName(index == 0 ? QStringLiteral("ColorPickerScale255") : QStringLiteral("ColorPickerScale1"));
      mode->setAccessibleName(index == 0 ? QStringLiteral("RGBA numeric scale times 255")
                                         : QStringLiteral("RGBA numeric scale times one"));
      mode->setToolTip(QStringLiteral("Numeric scaling only, not a legal RGB range. Above-one and negative RGB remain available in either encoding."));
      connect(mode, &QToolButton::clicked, this, [this, index] {
        rgba_normalized_ = index == 1;
        refresh_controls();
      });
      rgba_mode_buttons_[index] = mode; mode_layout->addWidget(mode);
    }
    rgba_mode_buttons_[0]->setChecked(true);
    rgba_footer->addWidget(mode_group);
    auto* copy_rgba = new QPushButton(this); copy_rgba->setFixedSize(30, 30);
    set_icon_button(copy_rgba, u"copy", QStringLiteral("Copy SDR rgba() color"), {16, 16});
    connect(copy_rgba, &QPushButton::clicked, this, [this] {
      QApplication::clipboard()->setText(
          QString::fromStdString(application::color_rgba_string(sdr_color())));
    });
    rgba_footer->addWidget(copy_rgba); rgba_footer->addStretch();
    root->addLayout(rgba_footer);
