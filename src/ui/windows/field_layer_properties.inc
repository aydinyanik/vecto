  template <typename Accessor>
  void layer_number(QVBoxLayout& layout, std::size_t index, const char* member, const char* label,
      Accessor pointer, double minimum = -1e9, double maximum = 1e9, double scale = 1) {
    using T = std::remove_cvref_t<std::invoke_result_t<Accessor, core::FieldAssignment&>>;
    core::FieldAssignment defaults;
    const double default_value = std::invoke(pointer, defaults) * scale;
    constexpr bool integral = std::is_integral_v<T>;
    auto* numeric = ui::make_numeric_field(QString::fromLatin1(label), default_value, {
        .object_name=QStringLiteral("FieldLayer_") + member, .minimum=minimum * scale, .maximum=maximum * scale,
        .decimals=integral ? 0 : 3, .step=integral ? 1 : .1, .fine=integral ? std::optional{1.0} : std::nullopt,
        .keyboard_tracking=false, .suffix=scale == 100 ? QStringLiteral("%") : QString{}}, nullptr);
    auto* field = numeric->editor();
    const auto refresh = [this, field, index, member = std::string(member), scale] {
      if (InspectorRefresh::preserve_pending_input(field, editor_)) return;
      show_component_numeric_mixed(*field, editor_.session.displayed_document(), layer_addresses(index, member), scale);
    };
    refresh(); value_refreshers_.push_back(refresh); bind_layer_key(field, index, member);
    connect(field, &QDoubleSpinBox::valueChanged, field, [this, index, pointer, scale](double value) {
      if (!numeric_edit_.begin("Edit Field layer") ||
          !numeric_edit_.check(edit_layer(index, [=](auto& layer) { std::invoke(pointer, layer) = static_cast<T>(value / scale); })))
        return;
      preview_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, field, [this] { finish_strength(true); });
    field->setEditingCanceledCallback([this] { finish_strength(false); }); layout.addWidget(numeric);
  }
  void build_layer_properties(QVBoxLayout& layout, const core::Uuid& owner, std::size_t index);
  // A captioned row for a layer choice; hide the returned row to hide both.
  QWidget* labeled_layer_row(QVBoxLayout& form, const QString& caption, QWidget* field);
