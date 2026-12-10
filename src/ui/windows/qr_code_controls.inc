  struct QrControl {
    std::string id;
    QWidget* row{};
    AnimationKeyButton* key{};
    std::function<void(const core::PropertyDescriptor&)> refresh;
  };
  std::vector<QrControl> qr_controls_;
  QLabel* qr_status_{};
  std::optional<core::QrCodeIntent> qr_status_intent_;

  bool qr_field_visible(std::string_view id) const;

  void set_qr_property(const std::string& id, core::PropertyValue value);

  template<class Base>
  void add_qr_text(QWidget* row, QVBoxLayout* layout, const core::QrCodeProperty& spec, QLabel* label) {
    const auto id = std::string(spec.id);
    auto* field = new QrPayloadField<Base>(row);
    label->setBuddy(field);
    field->setObjectName(QStringLiteral("Object_") + QString::fromStdString(id));
    field->setAccessibleName(QStringLiteral("QR Code ") + QString::fromUtf8(spec.label.data(), spec.label.size()));
    if constexpr (std::is_same_v<Base, QPlainTextEdit>) field->setFixedHeight(82);
    else field->setMaxLength(8192);
    if (id == "primitive.qr.start" || id == "primitive.qr.end") field->hint = QStringLiteral("20261231T180000Z");
    if (id == "primitive.qr.phone") field->hint = QStringLiteral("+1 202 555 0123");
    field->setToolTip(QStringLiteral("Enter to apply (Ctrl+Enter for multiline). Escape cancels. Alt-click the label or right-click to keyframe."));
    field->submitted = [this, id](std::string text) { set_qr_property(id, std::move(text)); };
    const auto initial = std::get<std::string>(spec.read(core::QrCodeIntent{}));
    bind_property_default(field, initial, [this, id](const std::string& text) { set_qr_property(id, text); });
    auto* key = authored_property_key(editor_, id, changed_, failed_, field, field, true);
    key->setBeforeCommand([field] { field->commit(); });
    layout->addWidget(field);
    qr_controls_.push_back({id, row, key, [field](const core::PropertyDescriptor& descriptor) {
      const QSignalBlocker block(field);
      field->refresh(descriptor.mixed ? QString{} : QString::fromStdString(std::get<std::string>(*descriptor.common_value)),
          descriptor.mixed);
    }});
  }

  void setup_qr_code_controls(QWidget* parent, QVBoxLayout* layout);

  std::size_t refresh_qr_code_controls(const std::vector<core::PropertyDescriptor>& descriptors);
